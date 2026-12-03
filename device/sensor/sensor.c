/**
  ******************************************************************************
  * @file    sensor.c
  * @brief   sensor 子系统的整数单位换算
  *
  *          记录格式要求加速度用毫重力（mg）、角速度用 0.1 度/秒（ddps）。
  *          这两步换算放在框架里，驱动只输出国际单位（m/s² 与 rad/s），
  *          这样三个传感器驱动的输出口径一致，换算只有一份实现。
  ******************************************************************************
  */

#include "device/sensor/sensor.h"

/* 1 g = 9.80665 m/s²，用定点：mg = (m/s²) / 9.80665 * 1000 = (m/s²) * 101.9716…
 * 取 1e6 定点系数 101971621 / 1e6，避免浮点。 */
#define MS2_TO_MG_NUM   101971621LL
#define RAD_TO_DDPS_NUM 572957795LL      /* 1 rad/s = 57.2957795 °/s，×10 = 572.957795 */

int32_t sensor_ms2_to_mg(int32_t val1, int32_t val2)
{
    /* 合成到 1e-6 定点：value = val1 * 1e6 + val2 */
    int64_t micro = (int64_t)val1 * 1000000LL + (int64_t)val2;

    return (int32_t)((micro * MS2_TO_MG_NUM) / 1000000000000LL);
}

int32_t sensor_rads_to_ddps(int32_t val1, int32_t val2)
{
    int64_t micro = (int64_t)val1 * 1000000LL + (int64_t)val2;

    return (int32_t)((micro * RAD_TO_DDPS_NUM) / 1000000000000LL);
}
