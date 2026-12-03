/**
  ******************************************************************************
  * @file    sensor_read.c
  * @brief   ICM-20608 自检固件：经 sensor v1 接口读数，串口打印并留在 RAM 里
  *
  *          不启动 uC/OS-II，`Board_Init()` 之后直接轮询，便于用
  *          tools/verify-sensor.sh 反复读取，也便于用调试器观察。
  *
  *          验收（DL-04）：
  *            - 初始化成功，WHO_AM_I 可读
  *            - 静止放置时合加速度接近 1 g（重力向量长度，与摆放方向无关）
  *            - 零偏：静止时三轴角速度绝对值都很小
  ******************************************************************************
  */

#include <stdbool.h>
#include <stdint.h>

#include "stm32f4xx_hal.h"

#include "board/board.h"
#include "board/devices.h"
#include "board/uart.h"

#include "device/device.h"
#include "device/sensor/sensor.h"
#include "device/sensor/icm20608.h"   /* struct icm20608_data，读 whoami */

#define READ_PERIOD_MS 500u

/* 供 tools/verify-sensor.sh 读取的结果（volatile：别被优化掉） */
volatile uint32_t g_sensor_read_done;      /* 读满 N 次后置 1 */
volatile uint32_t g_sensor_read_frames;    /* 成功读到的帧数 */
volatile uint32_t g_sensor_read_errors;    /* 失败次数 */
volatile int32_t  g_icm_whoami;            /* 驱动记下的 WHO_AM_I */
volatile int32_t  g_icm_ready;             /* device_is_ready() 结果 */
volatile int32_t  g_icm_accel_mg[3];       /* 最近一帧，毫重力（1 g = 1000 mg） */
volatile int32_t  g_icm_gyro_ddps[3];      /* 最近一帧，0.1 度/秒 */
volatile int32_t  g_icm_temp_mc;           /* 最近一帧模温，毫摄氏度 */
volatile int32_t  g_icm_accel_norm_mg;     /* 合加速度，毫重力 */
volatile int32_t  g_icm_gyro_norm_ddps;    /* 三轴角速度绝对值之和，0.1 度/秒 */

#define FRAMES_TO_REPORT 5u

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
  *        有符号右移 v >> 30 会做符号扩展，结果变成垃圾（第一版就是这么错的）。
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

static void report(const struct device *dev)
{
    struct sensor_value a[3], g[3], t;
    int err;

    err = sensor_sample_fetch(dev, SENSOR_CHAN_ALL);
    if (err != 0) {
        g_sensor_read_errors++;
        return;
    }
    if ((sensor_channel_get(dev, SENSOR_CHAN_ACCEL_XYZ, a) != 0) ||
        (sensor_channel_get(dev, SENSOR_CHAN_GYRO_XYZ,  g) != 0) ||
        (sensor_channel_get(dev, SENSOR_CHAN_DIE_TEMP, &t) != 0)) {
        g_sensor_read_errors++;
        return;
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

    g_icm_gyro_norm_ddps = abs32(g_icm_gyro_ddps[0]) +
                           abs32(g_icm_gyro_ddps[1]) +
                           abs32(g_icm_gyro_ddps[2]);

    g_sensor_read_frames++;
    if (g_sensor_read_frames >= FRAMES_TO_REPORT) {
        g_sensor_read_done = 1u;
    }

    Log_Printf("icm20608: a[mg] %ld %ld %ld |a|=%ld  g[0.1dps] %ld %ld %ld  t=%ld.%03ld C\n",
               (long)g_icm_accel_mg[0], (long)g_icm_accel_mg[1], (long)g_icm_accel_mg[2],
               (long)g_icm_accel_norm_mg,
               (long)g_icm_gyro_ddps[0], (long)g_icm_gyro_ddps[1], (long)g_icm_gyro_ddps[2],
               (long)(g_icm_temp_mc / 1000), (long)abs32(g_icm_temp_mc % 1000));
}

int main(void)
{
    const struct device *dev;

    Board_Init();                       /* 时钟、节拍、串口、端口、I2C、ICM-20608 */

    dev = &dev_icm20608;
    g_icm_ready = device_is_ready(dev) ? 1 : 0;
    if (g_icm_ready == 0) {
        Log_Printf("icm20608: 设备未就绪，检查 I2C2 接线与 0x68 地址\n");
    }
    g_icm_whoami = 0;                   /* 驱动把 WHO_AM_I 记在实例 data 里 */
    if (g_icm_ready != 0) {
        g_icm_whoami = ((const struct icm20608_data *)dev->data)->whoami;
    }

    for (;;) {
        if (g_icm_ready != 0) {
            report(dev);
        }
        HAL_Delay(READ_PERIOD_MS);
    }
}
