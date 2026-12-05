/**
  ******************************************************************************
  * @file    sampler.c
  * @brief   三个采样任务 + 样本输出任务
  *
  *          时序做法：
  *            每个采样任务维护一个"下一个截止时间"，单位是 DWT 周期。
  *            等截止时间时先 OSTimeDly 粗睡（留 1 ms 余量），再忙等最后不到 1 ms。
  *            uC/OS-II 的节拍是 1 ms，纯靠 OSTimeDly 只能保证"不早于"，
  *            偏差会累积到几百微秒甚至一个整拍，所以最后一毫秒必须用 DWT 忙等。
  *
  *          为什么要留 1 ms 余量：
  *            OSTimeDly(1) 的实际睡眠是 1~2 个节拍之间（取决于调用时刻在节拍周期里的位置），
  *            如果按"剩余毫秒取整"睡，偶尔会睡过头，直接错过截止时间。
  *            留 1 ms 有余量地睡，醒来后忙等的那段一定小于 1 ms。
  *
  *          共享 I²C2：ICM-20608(prio 2) 与 AP3216C(prio 3) 会竞争这条总线。
  *          每次事务前 OSMutexPend(I2C_MUTEX_PRIO=1)，事务结束 OSMutexPost。
  *          PIP 比两个使用者都高，所以不会出现 OS_ERR_PIP_LOWER。
  ******************************************************************************
  */

#include "includes.h"

#include "core/init.h"                  /* SYS_INIT */

#include "app/app_cfg.h"
#include "app/fft.h"
#include "app/log_store.h"
#include "app/proto.h"
#include "app/fastmath.h"

          /* sinf，仅自检用 */
#include "app/sampler.h"

#include "board/devices.h"              /* dev_icm20608 / dev_ap3216c / dev_aht21 */
#include "board/dwt.h"
#include "board/uart.h"                 /* Log_Printf */

#include "device/device.h"
#include "device/sensor/sensor.h"

/* ------------------------------------------------------------------ 编译期检查 */
/* 互斥量的 PIP 必须比所有使用者都高（数值更小），且不能与任务优先级重复 */
#if (I2C_MUTEX_PRIO >= SAMPLE_FAST_TASK_PRIO) || (I2C_MUTEX_PRIO >= SAMPLE_MED_TASK_PRIO)
#error "I2C_MUTEX_PRIO 必须小于两个采样任务的优先级，否则 OSMutexPend 返回 OS_ERR_PIP_LOWER 会泄漏锁"
#endif
#if (I2C_MUTEX_PRIO == SAMPLE_FAST_TASK_PRIO) || (I2C_MUTEX_PRIO == SAMPLE_MED_TASK_PRIO) || \
    (I2C_MUTEX_PRIO == SAMPLE_SLOW_TASK_PRIO) || (I2C_MUTEX_PRIO == LED_TASK_PRIO) ||        \
    (I2C_MUTEX_PRIO == KEY_TASK_PRIO) || (I2C_MUTEX_PRIO == SAMPLE_OUT_TASK_PRIO) ||         \
    (I2C_MUTEX_PRIO == CTRL_MUTEX_PRIO)
#error "I2C_MUTEX_PRIO 与某个任务或另一个互斥量的优先级重复了"
#endif
#if (CTRL_MUTEX_PRIO >= LED_TASK_PRIO) || (CTRL_MUTEX_PRIO >= KEY_TASK_PRIO)
#error "CTRL_MUTEX_PRIO 必须小于 LED 与按键任务的优先级"
#endif
#if (CTRL_MUTEX_PRIO == LED_TASK_PRIO) || (CTRL_MUTEX_PRIO == KEY_TASK_PRIO) || \
    (CTRL_MUTEX_PRIO == SAMPLE_FAST_TASK_PRIO) || (CTRL_MUTEX_PRIO == SAMPLE_MED_TASK_PRIO) || \
    (CTRL_MUTEX_PRIO == SAMPLE_SLOW_TASK_PRIO) || (CTRL_MUTEX_PRIO == SAMPLE_OUT_TASK_PRIO)
#error "CTRL_MUTEX_PRIO 与某个任务的优先级重复了"
#endif

/* ------------------------------------------------------------------ 统计量 */
volatile uint32_t g_samp_fast_period_us = SAMPLE_FAST_PERIOD_US;
volatile uint32_t g_samp_med_period_us  = SAMPLE_MED_PERIOD_US;
volatile uint32_t g_samp_slow_period_us = SAMPLE_SLOW_PERIOD_US;

volatile uint32_t g_samp_fast_count;
volatile uint32_t g_samp_med_count;
volatile uint32_t g_samp_slow_count;

volatile uint32_t g_samp_posted;
volatile uint32_t g_samp_post_fail;
volatile uint32_t g_samp_consumed;
volatile uint32_t g_samp_overrun;
volatile uint32_t g_samp_i2c_err;
volatile uint32_t g_samp_seq_gap;
/* 输出任务跑到哪一步（排障用：卡住时读它就知道停在哪个阶段）
 *   1 循环开始 2 抽队列 4 打印汇总（导出已移走，3/5/6 不再使用） */
volatile uint32_t g_task_out_stage;

volatile uint32_t g_samp_period_min_us;
volatile uint32_t g_samp_period_max_us;
volatile uint32_t g_samp_period_last_us;
volatile uint32_t g_samp_late_min_ns;
volatile uint32_t g_samp_late_max_ns;

volatile int32_t  g_samp_icm_mg[3];
volatile int32_t  g_samp_icm_ddps[3];
volatile int32_t  g_samp_ap_als;
volatile int32_t  g_samp_ap_prox;
volatile int32_t  g_samp_aht_temp_mc;
volatile int32_t  g_samp_aht_hum_mppm;

/* ------------------------------------------------------------------ 单调时间戳 */

static uint32_t s_us_last_cyc;
static uint64_t s_us_accum;
static int      s_us_init;

uint64_t Sampler_NowUs(void)
{
    OS_CPU_SR cpu_sr = 0;
    uint32_t  now;
    uint32_t  delta;

    OS_ENTER_CRITICAL();
    now = DWT_NowCycles();
    if (s_us_init == 0) {
        s_us_last_cyc = now;
        s_us_init = 1;
    }
    delta = now - s_us_last_cyc;                 /* 无符号相减，天然处理周期回绕 */
    s_us_last_cyc = now;
    s_us_accum += (uint64_t)(delta / DWT_CyclesPerUs());
    {
        const uint64_t v = s_us_accum;

        OS_EXIT_CRITICAL();
        return v;
    }
}

/* ------------------------------------------------------------------ 内部状态 */

/* 只保护 I²C2：这条总线上有 ICM-20608(prio 2) 与 AP3216C(prio 3) 两个使用者。
 *
 * ⚠️ AHT21 在 I²C3（PE0/PE1），这条总线只有它一个使用者，所以**不加锁**。
 *    原因：AHT21 一次转换要等 90 ms，如果把它也塞进同一把锁，等待期间锁被持有，
 *    200 Hz 任务会在 OSMutexPend 上阻塞 90 ms —— 实测就是这样丢掉 18 个周期、
 *    把周期抖动拉到 90 ms。等 I²C3 上出现第二个使用者时，要么再建一把 PIP < 4 的
 *    互斥量（需要重排优先级号），要么把 AHT21 的"触发/等待/读取"拆成三步。 */
static OS_EVENT *s_i2c_mutex;
static OS_EVENT *s_sample_q;            /* 样本队列 */

static OS_STK s_stk_fast[SAMPLE_TASK_STK_SIZE];
static OS_STK s_stk_med[SAMPLE_TASK_STK_SIZE];
static OS_STK s_stk_slow[SAMPLE_TASK_STK_SIZE];
static OS_STK s_stk_out[SAMPLE_OUT_TASK_STK_SIZE];
static OS_STK s_stk_log[LOG_TASK_STK_SIZE];

static samp_msg_t s_qbuf[SAMPLE_QUEUE_DEPTH];

/* 样本本体的落地缓冲。
 *
 * ⚠️ OSQPost() 只保存**指针**，所以绝不能把任务栈上的局部变量的地址投进去：
 *    消费者取到时那个栈槽早就被下一轮循环覆盖了。第一版就是这么错的，
 *    表现是消费侧序号几乎每帧都断号（1401 次/2 秒）。
 *
 * 这里是和队列同深度的环形池：只有投递成功才推进写指针，
 * 所以"在途样本数"永远等于队列长度（≤ 深度），两个指针不会互相追上。
 * 取槽、填写、投递放在同一个临界区里，避免三个采样任务抢同一个槽。 */
static samp_msg_t s_pool[SAMPLE_QUEUE_DEPTH];
static uint32_t   s_pool_head;

/**
  * @brief 带互斥量保护地读一次挂在这把锁上的总线上的传感器
  * @note  只在锁真的拿到时 Post：PIP 配错时 OSMutexPend 会把锁交出去却返回错误码，
  *        无条件 Post 会把不属于自己的锁释放掉。配置已用编译期检查挡住这种情况。
  */
static int sampler_fetch(const struct device *dev, enum sensor_channel chan)
{
    INT8U err;
    int rc;

    (void)OSMutexPend(s_i2c_mutex, 0u, &err);
    if (err != OS_ERR_NONE) {
        g_samp_i2c_err++;
        return -1;
    }

    rc = sensor_sample_fetch(dev, chan);
    (void)OSMutexPost(s_i2c_mutex);

    if (rc != 0) {
        g_samp_i2c_err++;
    }
    return rc;
}

/**
  * @brief 取一个落地缓冲、填好、投进队列（临界区内完成）
  * @note  队列满时不推进写指针，那条样本既没进队列也不会被下一轮读到；
  *        uC/OS-II 的 OSQPost 在满时返回 OS_ERR_Q_FULL，采样任务不能在这里阻塞。
  */
static void sampler_publish(uint8_t src, uint16_t seq, uint32_t t_us, const int32_t v[4])
{
    OS_CPU_SR  cpu_sr = 0;
    samp_msg_t *msg;
    INT8U       err;

    OS_ENTER_CRITICAL();
    msg = &s_pool[s_pool_head];
    msg->t_us = t_us;
    msg->t_hi = (uint16_t)(Sampler_NowUs() >> 32);
    msg->seq  = seq;
    msg->src  = src;
    msg->q0   = 0u;
    msg->v[0] = v[0];
    msg->v[1] = v[1];
    msg->v[2] = v[2];
    msg->v[3] = v[3];

    err = OSQPost(s_sample_q, (void *)msg);
    if (err == OS_ERR_NONE) {
        s_pool_head = (s_pool_head + 1u) % SAMPLE_QUEUE_DEPTH;
        g_samp_posted++;
    } else {
        g_samp_post_fail++;
    }
    OS_EXIT_CRITICAL();
}

/**
  * @brief 等到 deadline（DWT 周期）
  * @note  剩余超过 ~1.5 ms 就让出 CPU 粗睡，最后不到 1 ms 忙等。
  *        这样既不长时间占着 CPU，也不受节拍粒度影响。
  */
static void sampler_wait_until(uint32_t deadline)
{
    const uint32_t cyc_per_us = DWT_CyclesPerUs();

    for (;;) {
        int32_t rem = (int32_t)(deadline - DWT_NowCycles());

        if (rem <= 0) {
            return;
        }
        if ((uint32_t)rem > (cyc_per_us * 1500u)) {
            /* 留 1 ms 余量：OSTimeDly 的实际睡眠可能比请求值多出接近一拍 */
            uint32_t sleep_ms = ((uint32_t)rem / cyc_per_us) / 1000u;
            if (sleep_ms > 1u) {
                sleep_ms -= 1u;
            }
            if (sleep_ms > 0u) {
                OSTimeDly((INT16U)sleep_ms);
            }
        }
        /* 剩余 <= 1.5 ms：忙等 */
    }
}

/** @brief 记录醒来时刻相对截止时间的迟到量（ns），供抖动验收 */
static void sampler_record_late(uint32_t late_ns)
{
    if ((g_samp_late_max_ns == 0u) || (late_ns < g_samp_late_min_ns)) {
        g_samp_late_min_ns = late_ns;
    }
    if (late_ns > g_samp_late_max_ns) {
        g_samp_late_max_ns = late_ns;
    }
}

/** @brief 记录 200 Hz 任务的实测间隔，供抖动验收 */
static void sampler_record_period(uint32_t period_us)
{
    g_samp_period_last_us = period_us;

    if ((g_samp_period_min_us == 0u) || (period_us < g_samp_period_min_us)) {
        g_samp_period_min_us = period_us;
    }
    if (period_us > g_samp_period_max_us) {
        g_samp_period_max_us = period_us;
    }
}

/* ------------------------------------------------------------------ 采样任务 */

/**
  * @brief 200 Hz：ICM-20608
  * @note  时间戳与周期都用 DWT 微秒，避免节拍量化带来的漂移。
  */
static void Task_SampleFast(void *pdata)
{
    const uint32_t cyc_per_us = DWT_CyclesPerUs();
    const uint32_t period_cyc = SAMPLE_FAST_PERIOD_US * cyc_per_us;
    uint32_t next;
    uint32_t prev_cyc;
    uint16_t seq = 0u;

    (void)pdata;

    {
        /* 只取一次 DWT：任务启动时刻与第一个截止时间从同一个基准算起，
         * 否则第一个间隔会短几十到几百微秒，被当成抖动下限 */
        uint32_t t0 = DWT_NowCycles();

        prev_cyc = t0;
        next     = t0 + period_cyc;
    }

    for (;;) {
        uint32_t now_cyc;
        uint32_t now_us;
        int32_t v[4];
        struct sensor_value a[3];
        struct sensor_value w[3];
        struct sensor_value t;

        sampler_wait_until(next);
        now_cyc = DWT_NowCycles();
        now_us  = (uint32_t)Sampler_NowUs();

        /* 迟到量 = 醒来时刻 - 截止时刻（单位换算成 ns：周期/µs × 1000） */
        sampler_record_late((uint32_t)(now_cyc - next) * 1000u / cyc_per_us);

        /* 周期必须用**周期数**相减再换算：DWT 的 µs 计数在 168 MHz 下 25.6 秒
         * 回绕一次，直接拿 now_us - prev_us 会在回绕时得到一个巨大的无符号数。
         * 无符号 32 位周期数相减天然处理回绕。 */
        sampler_record_period((now_cyc - prev_cyc) / cyc_per_us);
        prev_cyc = now_cyc;

        if (sampler_fetch(DEVICE_GET(dev_icm20608), SENSOR_CHAN_ACCEL_XYZ) == 0) {
            if ((sensor_channel_get(DEVICE_GET(dev_icm20608), SENSOR_CHAN_ACCEL_XYZ, a) == 0) &&
                (sensor_channel_get(DEVICE_GET(dev_icm20608), SENSOR_CHAN_GYRO_XYZ, w) == 0) &&
                (sensor_channel_get(DEVICE_GET(dev_icm20608), SENSOR_CHAN_DIE_TEMP, &t) == 0)) {
                v[0] = sensor_ms2_to_mg(a[0].val1, a[0].val2);
                v[1] = sensor_ms2_to_mg(a[1].val1, a[1].val2);
                v[2] = sensor_ms2_to_mg(a[2].val1, a[2].val2);
                v[3] = t.val1 * 1000 + t.val2 / 1000;
                g_samp_icm_mg[0] = v[0];
                g_samp_icm_mg[1] = v[1];
                g_samp_icm_mg[2] = v[2];
                g_samp_icm_ddps[0] = sensor_rads_to_ddps(w[0].val1, w[0].val2);
                g_samp_icm_ddps[1] = sensor_rads_to_ddps(w[1].val1, w[1].val2);
                g_samp_icm_ddps[2] = sensor_rads_to_ddps(w[2].val1, w[2].val2);
                /* 给频谱页喂样本：用合加速度的模（单位毫重力），
                 * 振动分析看的是"加速度有多大"，不是某一轴带符号的值 */
                {
                    uint32_t sq = (uint32_t)(v[0] * v[0]) + (uint32_t)(v[1] * v[1]) +
                                  (uint32_t)(v[2] * v[2]);
                    uint32_t root = 0u;
                    uint32_t rem = 0u;

                    for (int b = 0; b < 16; b++) {
                        root <<= 1;
                        rem = (rem << 2) | (sq >> 30);
                        sq <<= 2;
                        if (root < rem) {
                            rem -= root + 1u;
                            root += 2u;
                        }
                    }
                    Fft_Push((float)(root >> 1));
                }
                sampler_publish(SAMP_SRC_ICM, seq++, now_us, v);
            }
        }
        g_samp_fast_count++;

        /* 排下一个截止时间；已经落后就重新对齐，别连着补拍 */
        next += period_cyc;
        if ((int32_t)(now_cyc - next) > 0) {
            g_samp_overrun++;
            next = DWT_NowCycles() + period_cyc;
        }
    }
}

/** @brief 10 Hz：AP3216C 光照 / 红外 / 接近 */
static void Task_SampleMed(void *pdata)
{
    const uint32_t cyc_per_us = DWT_CyclesPerUs();
    const uint32_t period_cyc = SAMPLE_MED_PERIOD_US * cyc_per_us;
    const struct device *dev = DEVICE_GET(dev_ap3216c);
    uint32_t next = DWT_NowCycles() + period_cyc;
    uint16_t seq = 0u;

    (void)pdata;

    for (;;) {
        int32_t out[4];
        struct sensor_value v[3];

        sampler_wait_until(next);

        if (sampler_fetch(dev, SENSOR_CHAN_ALL) == 0) {
            if (sensor_channel_get(dev, SENSOR_CHAN_ALL, v) == 0) {
                out[0] = v[0].val1;         /* als */
                out[1] = v[1].val1;         /* prox */
                out[2] = v[2].val1;         /* ir */
                out[3] = 0;
                g_samp_ap_als  = out[0];
                g_samp_ap_prox = out[1];
                sampler_publish(SAMP_SRC_AP, seq++, (uint32_t)Sampler_NowUs(), out);
            }
        }
        g_samp_med_count++;

        next += period_cyc;
        if ((int32_t)(DWT_NowCycles() - next) > 0) {
            g_samp_overrun++;
            next = DWT_NowCycles() + period_cyc;
        }
    }
}

/** @brief 1 Hz：AHT21 温度 / 湿度（转换要 90 ms，这段时间让出 CPU） */
static void Task_SampleSlow(void *pdata)
{
    const uint32_t cyc_per_us = DWT_CyclesPerUs();
    const uint32_t period_cyc = SAMPLE_SLOW_PERIOD_US * cyc_per_us;
    const struct device *dev = DEVICE_GET(dev_aht21);
    uint32_t next = DWT_NowCycles() + period_cyc;
    uint16_t seq = 0u;

    (void)pdata;

    for (;;) {
        int32_t out[4];
        struct sensor_value t, h;

        sampler_wait_until(next);

        /* I²C3 只有 AHT21 一个使用者，不拿 I²C2 的锁（见 s_i2c_mutex 的说明）。
         * 转换的 90 ms 等待在 Delay_Ms() 里让出 CPU，不阻塞其他任务。 */
        if (sensor_sample_fetch(dev, SENSOR_CHAN_ALL) == 0) {
            if ((sensor_channel_get(dev, SENSOR_CHAN_AMBIENT_TEMP, &t) == 0) &&
                (sensor_channel_get(dev, SENSOR_CHAN_HUMIDITY, &h) == 0)) {
                out[0] = t.val1 * 1000 + t.val2 / 1000;           /* 毫摄氏度 */
                out[1] = h.val1 * 1000000 + h.val2;               /* ppm */
                out[2] = 0;
                out[3] = 0;
                g_samp_aht_temp_mc = out[0];
                g_samp_aht_hum_mppm = out[1];
                sampler_publish(SAMP_SRC_AHT, seq++, (uint32_t)Sampler_NowUs(), out);
            }
        }
        g_samp_slow_count++;

        next += period_cyc;
        if ((int32_t)(DWT_NowCycles() - next) > 0) {
            g_samp_overrun++;
            next = DWT_NowCycles() + period_cyc;
        }
    }
}

/**
  * @brief 日志落盘任务（最低优先级）
  * @note  只做一件事：把日志环缓冲搬进 4 KB 块，攒满就写 Flash。
  *        写一块要约 86 ms（擦除 54 ms + 16 次页写），放在这里就不会挡住采样与输出。
  */
static void Task_Log(void *pdata)
{
    (void)pdata;

    for (;;) {
        Log_Service();

        /* 串口命令 'D'：把板载 Flash 里的日志导出去（tools/log_dump.py）。
         *
         * 导出放在这个任务里，不放样本输出任务：导出一块要等串口缓冲腾地方，
         * 几秒钟里输出任务就抽不了队列，200 Hz 的生产者在 160 ms 内把它灌满，
         * 投递失败一路涨（2026-12-05 实测 fail=7948）。日志任务是最低优先级，
         * 导出期间拖住的只有它自己。 */
        {
            uint8_t cmd = 0u;

            if ((UART_ReadByte(&cmd) != 0) && ((cmd == (uint8_t)'D') || (cmd == (uint8_t)'d'))) {
                (void)Log_Dump(0u);
            }
        }

        OSTimeDly(20u);                 /* 20 ms 一次：环 8 KB 够 1.1 秒的采样量 */
    }
}

/**
  * @brief 样本输出任务：把队列抽干并按 2 Hz 打印一行汇总
  * @note  它必须在每次醒来时把队列里的样本全部取走，否则 200 Hz 的生产者
  *        会在 160 ms 后把 32 深的队列灌满。
  */
static void Task_SampleOut(void *pdata)
{
    INT8U err;
    uint32_t printed_fast = 0u;
    uint32_t wake = 0u;
    uint16_t last_seq[3] = { 0u, 0u, 0u };
    uint8_t  have_seq[3] = { 0u, 0u, 0u };

    (void)pdata;

    for (;;) {
        g_task_out_stage = 1u;
        /* 每 50 ms 把队列抽干一次（200 Hz × 50 ms = 10 条，队列深 32，余量足够），
         * 每 10 次（500 ms）才打印一行。一开始写成"500 ms 醒一次"，结果 200 Hz
         * 生产者在 160 ms 内就把队列灌满了，投递失败每秒一百多条。 */
        OSTimeDly(50u);

        g_task_out_stage = 2u;
        /* OSQAccept(): 不阻塞地取一条；队列空时返回 NULL。
         * 不能用 OSQPend(..., 0, ...)：这个版本里 timeout=0 是"永久等"，
         * 而我们这里要的是把队列抽干后立刻去打印。 */
        for (;;) {
            const samp_msg_t *msg = (const samp_msg_t *)OSQAccept(s_sample_q, &err);

            if ((err != OS_ERR_NONE) || (msg == (const samp_msg_t *)0)) {
                break;                      /* 队列空了 */
            }
            g_samp_consumed++;

            /* 采集卡：把样本按帧发给 PC。发送不阻塞（写串口环形缓冲），
             * 所以 200 Hz 的流不会拖慢输出任务。 */
            Proto_SendSample(msg);

            /* 每个来源的序号应当连续。断号说明有样本在队列里丢了，
             * 这个判据不受"读取 posted 与 consumed 之间有新样本产生"的影响。 */
            if (msg->src < 3u) {
                if ((have_seq[msg->src] != 0u) &&
                    ((uint16_t)(msg->seq - last_seq[msg->src]) != 1u)) {
                    g_samp_seq_gap++;
                }
                last_seq[msg->src] = msg->seq;
                have_seq[msg->src] = 1u;
            }

            if (msg->src == SAMP_SRC_ICM) {
                printed_fast++;
            }
        }

        /* 只抽队列 + 定期打印。导出由 Task_Log 负责：这里若去做导出，
         * 队列必然被 200 Hz 的生产者灌满。 */
        g_task_out_stage = 4u;
        wake++;
        if ((wake % 10u) != 0u) {
            continue;                   /* 还没到 500 ms，只抽队列不打印 */
        }

        Log_Printf("samp: fast=%lu med=%lu slow=%lu posted=%lu used=%lu fail=%lu over=%lu "
                   "period=%lu..%lu us\n",
                   (unsigned long)g_samp_fast_count, (unsigned long)g_samp_med_count,
                   (unsigned long)g_samp_slow_count, (unsigned long)g_samp_posted,
                   (unsigned long)g_samp_consumed, (unsigned long)g_samp_post_fail,
                   (unsigned long)g_samp_overrun,
                   (unsigned long)g_samp_period_min_us, (unsigned long)g_samp_period_max_us);
        (void)printed_fast;
    }
}

/* ------------------------------------------------------------------ 初始化 */

/**
  * @brief FFT 自检：喂一段已知正弦，检查峰值 bin 与幅度
  * @note  合成信号 fs = 200 Hz、f = 5 Hz、幅度 1000（与"1 g"同量级），
  *        理论峰值 bin = 5 / 0.1953125 = 25.6 → 应在 25 或 26，
  *        幅度经窗补偿后应接近 1000。
  */
static void fft_selftest(void)
{
    static float mag[FFT_BINS];
    float peak = 0.0f;
    uint32_t bin;

    Fft_Init();
    /* 先灌满一个整窗（覆盖初始化前攒的样本） */
    for (uint32_t i = 0; i < FFT_SIZE; i++) {
        const float ang = 2.0f * 3.14159265f * 5.0f * (float)i / 200.0f;

        Fft_Push(1000.0f * Fm_Sinf(ang));
    }

    if (Fft_Compute(mag) != 0) {
        g_fft_selftest_ok = 0;
        return;
    }
    bin = Fft_PeakBin(mag, &peak);
    g_fft_selftest_peak_bin = bin;
    g_fft_selftest_peak = peak;

    {
        const float peak_hz = (float)bin * FFT_BIN_HZ;
        const int freq_ok = (peak_hz > 4.5f) && (peak_hz < 5.5f);
        const int amp_ok = (peak > 850.0f) && (peak < 1150.0f);

        g_fft_selftest_ok = (freq_ok && amp_ok) ? 1 : 0;
    }

    /* 清空环形缓冲，别把合成信号留给实时频谱 */
    for (uint32_t i = 0; i < FFT_SIZE; i++) {
        Fft_Push(0.0f);
    }
}

int Sampler_Init(void)
{
    INT8U err;

    DWT_Init();                 /* 采样任务的截止时间依赖它；软 I²C 也调同一个 */
    fft_selftest();             /* 自检在任务启动之前跑，不受采样干扰 */

    s_i2c_mutex = OSMutexCreate(I2C_MUTEX_PRIO, &err);
    if (err != OS_ERR_NONE) {
        return -1;
    }

    /* 旧接口：OSQCreate(start, size) 直接返回控制块，失败返回 NULL */
    s_sample_q = OSQCreate((void **)&s_qbuf[0], SAMPLE_QUEUE_DEPTH);
    if (s_sample_q == (OS_EVENT *)0) {
        return -1;
    }

    /* 采样任务先建、输出任务后建；真正的先后由优先级决定，不靠创建顺序 */
    if (OSTaskCreate(Task_SampleFast, (void *)0, &s_stk_fast[SAMPLE_TASK_STK_SIZE - 1],
                     SAMPLE_FAST_TASK_PRIO) != OS_ERR_NONE) {
        return -1;
    }
    if (OSTaskCreate(Task_SampleMed, (void *)0, &s_stk_med[SAMPLE_TASK_STK_SIZE - 1],
                     SAMPLE_MED_TASK_PRIO) != OS_ERR_NONE) {
        return -1;
    }
    if (OSTaskCreate(Task_SampleSlow, (void *)0, &s_stk_slow[SAMPLE_TASK_STK_SIZE - 1],
                     SAMPLE_SLOW_TASK_PRIO) != OS_ERR_NONE) {
        return -1;
    }
    if (OSTaskCreate(Task_SampleOut, (void *)0, &s_stk_out[SAMPLE_OUT_TASK_STK_SIZE - 1],
                     SAMPLE_OUT_TASK_PRIO) != OS_ERR_NONE) {
        return -1;
    }
    if (OSTaskCreate(Task_Log, (void *)0, &s_stk_log[LOG_TASK_STK_SIZE - 1],
                     LOG_TASK_PRIO) != OS_ERR_NONE) {
        return -1;
    }
    return 0;
}

SYS_INIT(Sampler_Init, APPLICATION, 10);
