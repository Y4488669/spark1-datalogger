/**
  ******************************************************************************
  * @file    app.c
  * @brief   两个用户任务：LED 效果输出 + 按键控制
  *
  *          分工：
  *            Task_KEY (prio 5) : 每 10ms 扫一次按键，消抖后把事件翻译成
  *                                对共享控制块 ctrl_t 的修改
  *            Task_LED (prio 4) : 每轮读一次控制块快照，按模式点亮 LED，
  *                                然后 OSTimeDly(delay_ms) 让出 CPU
  *
  *          ctrl_t 被两个任务访问，用 uC/OS-II 的互斥量（OSMutex）保护。
  *          这里用的是"快照读"：LED 任务一次性把整块拷出来，之后自由使用，
  *          持锁时间极短，不会影响按键响应。
  *
  *          按键功能（星火一号板载，低电平有效）：
  *            KEY0 (LEFT)  : 切换 LED 模式
  *            KEY1 (DOWN)  : 加快（延时 -100ms，最小 100ms）
  *            KEY2 (RIGHT) : 变慢（延时 +100ms，最大 1000ms）
  *            WK_UP (UP)   : 暂停 / 继续
  ******************************************************************************
  */

#include "includes.h"

#include "core/init.h"          /* SYS_INIT */
#include "board/devices.h"         /* 板级设备声明：dev_led_red / dev_led_blue */
#include "device/led/led.h"       /* led 子系统 API：led_on / led_off */

/* ------------------------------------------------------------------ 编译期检查 */
/* 互斥量的 PIP 必须比所有使用它的任务优先级都高（数值更小），详见 app_cfg.h */
#if (CTRL_MUTEX_PRIO >= LED_TASK_PRIO) || (CTRL_MUTEX_PRIO >= KEY_TASK_PRIO)
#error "CTRL_MUTEX_PRIO 必须小于 LED_TASK_PRIO 和 KEY_TASK_PRIO，否则 OSMutexPend 会返回 OS_ERR_PIP_LOWER 导致锁泄漏"
#endif

/* ------------------------------------------------------------------ 控制块 */

/* LED 显示模式 */
typedef enum
{
    LED_MODE_TRIO = 0,          /* 红 → 蓝 → 红蓝同亮 → 全灭（原例程的效果） */
    LED_MODE_BLINK_R,           /* 只闪红灯（慢速闪烁） */
    LED_MODE_BLINK_B,           /* 只闪蓝灯（慢速闪烁） */
    LED_MODE_ALTERNATE,         /* 红蓝交替 */
    LED_MODE_SOS,               /* 红灯 SOS 摩尔斯码，蓝灯常暗 */
    LED_MODE_COUNT
} led_mode_t;

/* 任务间共享的控制参数 */
typedef struct
{
    led_mode_t mode;            /* 当前显示模式 */
    uint16_t   delay_ms;        /* 每步延时（ms） */
    uint8_t    paused;          /* 1 = 暂停（全部熄灭） */
} ctrl_t;

static ctrl_t    s_ctrl =
{
    LED_MODE_TRIO,
    CTRL_DELAY_DEFAULT_MS,
    0u
};
static OS_EVENT *s_ctrl_mutex;          /* 保护 s_ctrl 的互斥量 */

/* ------------------------------------------------------------------ LED 输出小包装 */

/* 逻辑 1 = 亮。真机和框架都按"亮"的语义调用，共阳的极性由设备配置处理 */
static inline void Led_R(int on)
{
    if (on) { (void)led_on(DEVICE_GET(dev_led_red), 0u); }
    else    { (void)led_off(DEVICE_GET(dev_led_red), 0u); }
}

static inline void Led_B(int on)
{
    if (on) { (void)led_on(DEVICE_GET(dev_led_blue), 0u); }
    else    { (void)led_off(DEVICE_GET(dev_led_blue), 0u); }
}

/* ------------------------------------------------------------------ 内部函数 */

/**
  * @brief  创建任务间共享资源（互斥量）
  * @note   注册在 POST_KERNEL 级：OSMutexCreate() 依赖 OSInit() 建好的事件空闲链，
  *         所以不能放在 PRE_KERNEL 级（那样会返回 OS_ERR_PEVENT_NULL）。
  */
static int app_ctrl_init(void)
{
    INT8U err;

    s_ctrl_mutex = OSMutexCreate(CTRL_MUTEX_PRIO, &err);
    if (err != OS_ERR_NONE)
    {
        /* 创建失败一般是 OS_MAX_EVENTS 不够；返回非 0 让 sys_init_run_level() 记一笔 */
        return -1;
    }
    return 0;
}

SYS_INIT(app_ctrl_init, POST_KERNEL, 0);

/**
  * @brief  读取控制块快照（加锁拷贝，之后不再持锁）
  * @param  out 输出；只有成功持锁并拷贝时才修改 out
  * @note   OSMutexPend 在 PIP 配置错误（OS_ERR_PIP_LOWER）时会把锁交出去但返回错误码，
  *         所以这里在拿不到期望结果时补一次 OSMutexPost：
  *         若确实不持有锁，Post 只会返回 OS_ERR_MUTEX_OWNER，无副作用。
  */
static void Ctrl_Get(ctrl_t *out)
{
    INT8U err;

    (void)OSMutexPend(s_ctrl_mutex, 0u, &err);
    if (err == OS_ERR_NONE)
    {
        *out = s_ctrl;
        (void)OSMutexPost(s_ctrl_mutex);
    }
    else if (err == OS_ERR_PIP_LOWER)
    {
        (void)OSMutexPost(s_ctrl_mutex);    /* 兜底：把误占的锁还回去，避免死锁 */
    }
}

/**
  * @brief  按当前参数刷新一次 LED 输出
  * @param  c    控制参数
  * @param  step 步进计数（调用者维护，每轮 +1）
  */
static void Led_Output(const ctrl_t *c, uint32_t step)
{
    if (c->paused)
    {
        (void)led_off(DEVICE_GET(dev_led_red), 0u);
        (void)led_off(DEVICE_GET(dev_led_blue), 0u);
        return;
    }

    switch (c->mode)
    {
    case LED_MODE_TRIO:
        switch (step & 0x03u)
        {
        case 0u:  Led_R(1); Led_B(0); break;    /* 红 */
        case 1u:  Led_R(0); Led_B(1); break;    /* 蓝 */
        case 2u:  Led_R(1); Led_B(1); break;    /* 红蓝同亮 */
        default:  Led_R(0); Led_B(0); break;    /* 全灭 */
        }
        break;

    case LED_MODE_BLINK_R:
        Led_R((step & 0x01u) != 0u ? 0 : 1);
        Led_B(0);
        break;

    case LED_MODE_BLINK_B:
        Led_R(0);
        Led_B((step & 0x01u) != 0u ? 0 : 1);
        break;

    case LED_MODE_ALTERNATE:
        if ((step & 0x01u) == 0u) { Led_R(1); Led_B(0); }
        else                     { Led_R(0); Led_B(1); }
        break;

    case LED_MODE_SOS:
    {
        /* SOS = ... --- ...   单位时长 = delay_ms/3，这里用一个 16 步序列近似
         * 1 = 亮，0 = 灭（每个元素占一个 delay_ms/3 的节拍） */
        static const uint8_t sos[] =
        {
            1, 0, 1, 0, 1, 0, 0, 0,      /* ... */
            1, 1, 1, 0, 0, 0, 0, 0       /* --- */
        };
        uint32_t idx = step % (sizeof(sos) / sizeof(sos[0]));
        Led_R((sos[idx] != 0u) ? 1 : 0);
        Led_B(0);
        break;
    }

    default:
        Led_R(0);
        Led_B(0);
        break;
    }
}

/* ------------------------------------------------------------------ 任务 */

/**
  * @brief  按键任务
  * @note   每 KEY_SCAN_PERIOD_MS 扫一次；有事件时加锁改控制参数，持锁时间极短
  */
void Task_KEY(void *p_arg)
{
    INT8U err;

    (void)p_arg;

    for (;;)
    {
        key_event_t ev = KEY_Scan();

        if (ev != KEY_EVENT_NONE)
        {
            (void)OSMutexPend(s_ctrl_mutex, 0u, &err);
            if (err == OS_ERR_NONE)
            {
                switch (ev)
                {
                case KEY_EVENT_KEY0:                        /* LEFT：切换模式 */
                    s_ctrl.mode = (led_mode_t)((s_ctrl.mode + 1) % LED_MODE_COUNT);
                    s_ctrl.paused = 0u;                     /* 换模式时自动退出暂停 */
                    break;

                case KEY_EVENT_KEY1:                        /* DOWN：加快 */
                    if (s_ctrl.delay_ms > (CTRL_DELAY_MIN_MS + CTRL_DELAY_STEP_MS))
                    {
                        s_ctrl.delay_ms = (uint16_t)(s_ctrl.delay_ms - CTRL_DELAY_STEP_MS);
                    }
                    else
                    {
                        s_ctrl.delay_ms = CTRL_DELAY_MIN_MS;
                    }
                    break;

                case KEY_EVENT_KEY2:                        /* RIGHT：变慢 */
                    if (s_ctrl.delay_ms < (CTRL_DELAY_MAX_MS - CTRL_DELAY_STEP_MS))
                    {
                        s_ctrl.delay_ms = (uint16_t)(s_ctrl.delay_ms + CTRL_DELAY_STEP_MS);
                    }
                    else
                    {
                        s_ctrl.delay_ms = CTRL_DELAY_MAX_MS;
                    }
                    break;

                case KEY_EVENT_UP:                          /* WK_UP：暂停/继续 */
                    s_ctrl.paused = (uint8_t)(!s_ctrl.paused);
                    break;

                default:
                    break;
                }
                (void)OSMutexPost(s_ctrl_mutex);
            }
        }

        OSTimeDlyHMSM(0, 0, 0, KEY_SCAN_PERIOD_MS);
    }
}

/**
  * @brief  LED 效果任务
  */
void Task_LED(void *p_arg)
{
    ctrl_t   c    = { LED_MODE_TRIO, CTRL_DELAY_DEFAULT_MS, 0u };  /* 首轮默认值 */
    uint32_t step = 0u;

    (void)p_arg;

    /* 打开统计任务（os_cfg.h 中 OS_TASK_STAT_EN = 1），用于统计 OSCPUUsage */
    OSStatInit();

    for (;;)
    {
        Ctrl_Get(&c);
        Led_Output(&c, step);
        step++;

        /* 暂停时用短延时轮询，保证按键能及时恢复；
         * SOS 模式用更细的节拍（delay/3）来区分点划 */
        if (c.paused)
        {
            OSTimeDlyHMSM(0, 0, 0, 50);
        }
        else if (c.mode == LED_MODE_SOS)
        {
            OSTimeDlyHMSM(0, 0, 0, (uint16_t)(c.delay_ms / 3u));
        }
        else
        {
            OSTimeDlyHMSM(0, 0, 0, c.delay_ms);
        }
    }
}
