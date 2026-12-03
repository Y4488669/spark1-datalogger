/**
  ******************************************************************************
  * @file    sensor.h
  * @brief   sensor 子系统 API（照 Zephyr v1 的 sensor.h，不实现 v2/rtio）
  *
  *          为什么只做 v1：本项目三个传感器与上位代码都只用
  *          sensor_sample_fetch() + sensor_channel_get() + struct sensor_value，
  *          Zephyr 的 v2 异步流式接口（rtio / iodev / sensor_read）在
  *          spark1_datalogger 里一处也没用。取舍见
  *          docs/decisions/sensor-api-v1.md。
  *
  *          与 Zephyr 的差异：没有 attr_set/attr_get 的通用属性表（本项目的量程与
  *          采样率在实例配置里定死），没有 trigger（事件触发）与 decoder（流式解码）。
  ******************************************************************************
  */

#ifndef DEVICE_SENSOR_H_
#define DEVICE_SENSOR_H_

#include <errno.h>
#include <stdint.h>

#include "device/device.h"

#ifdef __cplusplus
extern "C" {
#endif

/** 一个传感器通道的值：val1 是整数部分，val2 是小数部分（百万分之一） */
struct sensor_value {
    int32_t val1;
    int32_t val2;       /* 1e-6 单位 */
};

/* ---------------------------------------------------------------- 通道 */
/** 通道编号。数值取自 Zephyr 的同名枚举，方便以后对照源码 */
enum sensor_channel {
    SENSOR_CHAN_ACCEL_X = 0,
    SENSOR_CHAN_ACCEL_Y,
    SENSOR_CHAN_ACCEL_Z,
    SENSOR_CHAN_ACCEL_XYZ,      /* 一次取三轴，写入 val[0..2] */
    SENSOR_CHAN_GYRO_X,
    SENSOR_CHAN_GYRO_Y,
    SENSOR_CHAN_GYRO_Z,
    SENSOR_CHAN_GYRO_XYZ,
    SENSOR_CHAN_DIE_TEMP,
    SENSOR_CHAN_AMBIENT_TEMP,   /* 摄氏度 */
    SENSOR_CHAN_HUMIDITY,       /* 百分比 */
    SENSOR_CHAN_LIGHT,          /* 环境光，单位 lux */
    SENSOR_CHAN_PROX,           /* 接近，无量纲 */
    SENSOR_CHAN_IR,             /* 红外强度，无量纲 */
    SENSOR_CHAN_ALL,            /* 取该设备支持的全部通道 */
};

/* ---------------------------------------------------------------- 驱动接口 */

typedef int (*sensor_sample_fetch_t)(const struct device *dev,
                                     enum sensor_channel chan);
typedef int (*sensor_channel_get_t)(const struct device *dev,
                                    enum sensor_channel chan,
                                    struct sensor_value *val);

struct sensor_driver_api {
    sensor_sample_fetch_t sample_fetch;   /* 必选：触发一次转换并把结果读进驱动内部 */
    sensor_channel_get_t  channel_get;    /* 必选：把内部结果换算成物理量输出 */
};

/* ---------------------------------------------------------------- 调用接口 */

/**
  * @brief 让传感器采样一次
  * @param chan 只要某几类通道时传对应通道，全部采样传 SENSOR_CHAN_ALL
  * @return 0 成功；驱动未实现返回 -ENOTSUP
  */
static inline int sensor_sample_fetch(const struct device *dev, enum sensor_channel chan)
{
    const struct sensor_driver_api *api;

    if (dev == NULL || dev->api == NULL) {
        return -ENOTSUP;
    }
    api = (const struct sensor_driver_api *)dev->api;
    if (api->sample_fetch == NULL) {
        return -ENOTSUP;
    }
    return api->sample_fetch(dev, chan);
}

/**
  * @brief 取上一次采样得到的物理量
  * @param val 单通道时写 val[0]；XXX_XYZ 这类组合通道写 val[0..2]
  */
static inline int sensor_channel_get(const struct device *dev, enum sensor_channel chan,
                                     struct sensor_value *val)
{
    const struct sensor_driver_api *api;

    if (dev == NULL || dev->api == NULL || val == NULL) {
        return -ENOTSUP;
    }
    api = (const struct sensor_driver_api *)dev->api;
    if (api->channel_get == NULL) {
        return -ENOTSUP;
    }
    return api->channel_get(dev, chan, val);
}

/* ---------------------------------------------------------------- 单位换算 */

/** @brief 转为 double（只有调试/打印用；任务里优先用整数运算） */
static inline double sensor_value_to_double(const struct sensor_value *val)
{
    return (double)val->val1 + (double)val->val2 / 1000000.0;
}

/** @brief 从 double 构造，四舍五入到 1e-6 */
static inline void sensor_value_from_double(struct sensor_value *val, double in)
{
    val->val1 = (int32_t)in;
    val->val2 = (int32_t)((in - (double)val->val1) * 1000000.0);
}

/** @brief 毫重力（1 g = 1000 mg）换算：m/s² → mg，用整数与定点避免浮点抖动 */
int32_t sensor_ms2_to_mg(int32_t val1, int32_t val2);

/** @brief 弧度/秒 → 0.1 度/秒（记录格式要求） */
int32_t sensor_rads_to_ddps(int32_t val1, int32_t val2);

#ifdef __cplusplus
}
#endif

#endif /* DEVICE_SENSOR_H_ */
