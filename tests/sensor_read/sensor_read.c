/**
  ******************************************************************************
  * @file    sensor_read.c
  * @brief   三传感器自检固件：经 sensor v1 接口读数，串口打印并留在 RAM 里
  *
  *          不启动 uC/OS-II，`Board_Init()` 之后直接轮询，便于用
  *          tools/verify-sensor.sh 反复读取，也便于用调试器观察。
  *
  *          验收：
  *            DL-04  ICM-20608：合加速度接近 1 g、静止时角速度小、模温合理
  *            DL-05  AP3216C：光照/红外/接近三个通道都在读、遮挡时接近量变化
  *            DL-06  AHT21：已标定、温度与湿度在合理范围
  ******************************************************************************
  */

#include <stdint.h>

#include "stm32f4xx_hal.h"

#include "board/board.h"
#include "board/delay.h"
#include "board/devices.h"
#include "board/uart.h"

#include "device/device.h"
#include "device/sensor/sensor.h"
#include "device/sensor/icm20608.h"     /* struct icm20608_data，读 whoami */
#include "device/sensor/ap3216c.h"      /* struct ap3216c_data */
#include "device/sensor/aht21.h"        /* struct aht21_data */

#define ICM_PERIOD_MS  500u
#define AP_PERIOD_MS   500u
#define AHT_PERIOD_MS  1000u

/* ------------------------------------------------ 供 tools/verify-sensor.sh 读 */

volatile uint32_t g_sensor_read_frames;     /* 一轮三颗都成功走完的次数 */
volatile uint32_t g_sensor_read_errors;     /* 任一颗失败的次数 */

/* ICM-20608（DL-04） */
volatile int32_t  g_icm_ready;
volatile int32_t  g_icm_whoami;
volatile uint32_t g_icm_frames;
volatile int32_t  g_icm_accel_mg[3];
volatile int32_t  g_icm_gyro_ddps[3];
volatile int32_t  g_icm_temp_mc;
volatile int32_t  g_icm_accel_norm_mg;
volatile int32_t  g_icm_gyro_norm_ddps;

/* AP3216C（DL-05） */
volatile int32_t  g_ap_ready;
volatile uint32_t g_ap_frames;
volatile int32_t  g_ap_als;
volatile int32_t  g_ap_ir;
volatile int32_t  g_ap_prox;
volatile int32_t  g_ap_near;                /* 物体检测标志：0/1 */
volatile int32_t  g_ap_prox_min;            /* 观察窗口内的最小/最大接近量 */
volatile int32_t  g_ap_prox_max;
volatile int32_t  g_ap_als_min;
volatile int32_t  g_ap_als_max;

/* AHT21（DL-06） */
volatile int32_t  g_aht_ready;
volatile int32_t  g_aht_cal_ok;
volatile uint32_t g_aht_frames;
volatile int32_t  g_aht_temp_mc;
volatile int32_t  g_aht_hum_mppm;

/* SysTick 已在板级初始化里配好，这里只喂 HAL 的毫秒计数器 */
void SysTick_Handler(void)
{
    HAL_IncTick();
}

static int32_t abs32(int32_t v)
{
    return (v < 0) ? -v : v;
}

/**
  * @brief 整数平方根（逐位逼近），算合加速度的模
  * @note  必须用 uint32_t：算法里 v <<= 2 会把 1e6 量级的输入左移溢出，
  *        有符号右移 v >> 30 会做符号扩展，结果变成垃圾。
  */
static int32_t isqrt32(uint32_t v)
{
    uint32_t rem = 0, root = 0;
    int i;

    if (v == 0u) {
        return 0;
    }
    for (i = 0; i < 16; i++) {
        root <<= 1;
        rem = (rem << 2) | (v >> 30);
        v <<= 2;
        if (root < rem) {
            rem -= root + 1;
            root += 2;
        }
    }
    return root >> 1;
}

/* ---------------------------------------------------------------- ICM-20608 */

static int read_icm(const struct device *dev)
{
    struct sensor_value a[3], g[3], t;
    int err;

    err = sensor_sample_fetch(dev, SENSOR_CHAN_ALL);
    if (err != 0) {
        return err;
    }
    if ((sensor_channel_get(dev, SENSOR_CHAN_ACCEL_XYZ, a) != 0) ||
        (sensor_channel_get(dev, SENSOR_CHAN_GYRO_XYZ,  g) != 0) ||
        (sensor_channel_get(dev, SENSOR_CHAN_DIE_TEMP, &t) != 0)) {
        return -1;
    }

    for (int i = 0; i < 3; i++) {
        /* 记录格式要毫重力与 0.1 度/秒，换算函数在 sensor.c 里只有一份实现 */
        g_icm_accel_mg[i]  = sensor_ms2_to_mg(a[i].val1, a[i].val2);
        g_icm_gyro_ddps[i] = sensor_rads_to_ddps(g[i].val1, g[i].val2);
    }
    g_icm_temp_mc = t.val1 * 1000 + t.val2 / 1000;

    g_icm_accel_norm_mg = isqrt32((uint32_t)(g_icm_accel_mg[0] * g_icm_accel_mg[0]) +
                                  (uint32_t)(g_icm_accel_mg[1] * g_icm_accel_mg[1]) +
                                  (uint32_t)(g_icm_accel_mg[2] * g_icm_accel_mg[2]));
    g_icm_gyro_norm_ddps = abs32(g_icm_gyro_ddps[0]) + abs32(g_icm_gyro_ddps[1]) +
                           abs32(g_icm_gyro_ddps[2]);
    g_icm_frames++;

    Log_Printf("icm: a[mg] %ld %ld %ld |a|=%ld  g[0.1dps] %ld %ld %ld  t=%ld.%03ld C\n",
               (long)g_icm_accel_mg[0], (long)g_icm_accel_mg[1], (long)g_icm_accel_mg[2],
               (long)g_icm_accel_norm_mg,
               (long)g_icm_gyro_ddps[0], (long)g_icm_gyro_ddps[1], (long)g_icm_gyro_ddps[2],
               (long)(g_icm_temp_mc / 1000), (long)abs32(g_icm_temp_mc % 1000));
    return 0;
}

/* ---------------------------------------------------------------- AP3216C */

static int read_ap(const struct device *dev)
{
    struct sensor_value v[3];
    int err;

    err = sensor_sample_fetch(dev, SENSOR_CHAN_ALL);
    if (err != 0) {
        return err;
    }
    if (sensor_channel_get(dev, SENSOR_CHAN_ALL, v) != 0) {
        return -1;
    }

    g_ap_als  = v[0].val1;
    g_ap_prox = v[1].val1;
    g_ap_ir   = v[2].val1;
    g_ap_near = ((const struct ap3216c_data *)dev->data)->object_near;

    if ((g_ap_frames == 0u) || (g_ap_prox < g_ap_prox_min)) {
        g_ap_prox_min = g_ap_prox;
    }
    if ((g_ap_frames == 0u) || (g_ap_prox > g_ap_prox_max)) {
        g_ap_prox_max = g_ap_prox;
    }
    if ((g_ap_frames == 0u) || (g_ap_als < g_ap_als_min)) {
        g_ap_als_min = g_ap_als;
    }
    if ((g_ap_frames == 0u) || (g_ap_als > g_ap_als_max)) {
        g_ap_als_max = g_ap_als;
    }
    g_ap_frames++;

    Log_Printf("ap: als=%ld ir=%ld prox=%ld near=%ld\n",
               (long)g_ap_als, (long)g_ap_ir, (long)g_ap_prox, (long)g_ap_near);
    return 0;
}

/* ---------------------------------------------------------------- AHT21 */

static int read_aht(const struct device *dev)
{
    struct sensor_value t, h;
    int err;

    err = sensor_sample_fetch(dev, SENSOR_CHAN_ALL);
    if (err != 0) {
        return err;
    }
    if ((sensor_channel_get(dev, SENSOR_CHAN_AMBIENT_TEMP, &t) != 0) ||
        (sensor_channel_get(dev, SENSOR_CHAN_HUMIDITY, &h) != 0)) {
        return -1;
    }

    g_aht_temp_mc = t.val1 * 1000 + t.val2 / 1000;
    g_aht_hum_mppm = h.val1 * 1000000 + h.val2;
    g_aht_frames++;

    Log_Printf("aht: t=%ld.%03ld C  rh=%ld.%02ld %%\n",
               (long)(g_aht_temp_mc / 1000), (long)abs32(g_aht_temp_mc % 1000),
               (long)(g_aht_hum_mppm / 1000000),
               (long)abs32((g_aht_hum_mppm % 1000000) / 10000));
    return 0;
}

int main(void)
{
    uint32_t tick = 0u;

    Board_Init();                       /* 时钟、节拍、串口、端口、I²C、三颗传感器 */

    g_icm_ready = device_is_ready(&dev_icm20608) ? 1 : 0;
    g_ap_ready  = device_is_ready(&dev_ap3216c) ? 1 : 0;
    g_aht_ready = device_is_ready(&dev_aht21) ? 1 : 0;

    if (g_icm_ready != 0) {
        g_icm_whoami = ((const struct icm20608_data *)dev_icm20608.data)->whoami;
    }
    if (g_aht_ready != 0) {
        g_aht_cal_ok = ((const struct aht21_data *)dev_aht21.data)->cal_ok;
    }
    Log_Printf("ready: icm=%ld ap=%ld aht=%ld (cal=%ld)\n",
               (long)g_icm_ready, (long)g_ap_ready, (long)g_aht_ready, (long)g_aht_cal_ok);

    for (;;) {
        int expected = 0;
        int ok = 0;
        /* AHT21 转换要 90 ms，按 1 Hz 读，别跟着 500 ms 的节奏 */
        const int aht_due = ((g_aht_ready != 0) &&
                             ((tick % (AHT_PERIOD_MS / AP_PERIOD_MS)) == 0u));

        if (g_icm_ready != 0) {
            expected++;
            if (read_icm(&dev_icm20608) == 0) {
                ok++;
            }
        }
        if (g_ap_ready != 0) {
            expected++;
            if (read_ap(&dev_ap3216c) == 0) {
                ok++;
            }
        }
        if (aht_due != 0) {
            expected++;
            if (read_aht(&dev_aht21) == 0) {
                ok++;
            }
        }

        if ((expected > 0) && (ok == expected)) {
            g_sensor_read_frames++;
        } else {
            g_sensor_read_errors++;
        }

        tick++;
        Delay_Ms(AP_PERIOD_MS);
    }
}
