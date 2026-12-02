/**
  ******************************************************************************
  * @file    led.h
  * @brief   led 子系统 API
  *
  *          抽象的是"逻辑灯"：一个 led 设备下面是若干个通道，每个通道最终落到一个
  *          gpio 引脚。是否共阳（低电平点亮）由设备配置决定，调用者不用关心。
  ******************************************************************************
  */

#ifndef DEVICE_LED_H_
#define DEVICE_LED_H_

#include <errno.h>

#include "device/device.h"

#ifdef __cplusplus
extern "C" {
#endif

struct led_driver_api {
    /** value 0 = 灭，大于 0 = 亮（本工程没有 PWM，按 100 处理） */
    int (*set_brightness)(const struct device *dev, uint32_t led, uint8_t value);
};

/** @brief 点亮第 led 个通道 */
static inline int led_on(const struct device *dev, uint32_t led)
{
    const struct led_driver_api *api;

    if (dev == NULL || dev->api == NULL) {
        return -ENOTSUP;
    }
    api = (const struct led_driver_api *)dev->api;
    if (api->set_brightness == NULL) {
        return -ENOTSUP;
    }
    return api->set_brightness(dev, led, 100u);
}

/** @brief 熄灭第 led 个通道 */
static inline int led_off(const struct device *dev, uint32_t led)
{
    const struct led_driver_api *api;

    if (dev == NULL || dev->api == NULL) {
        return -ENOTSUP;
    }
    api = (const struct led_driver_api *)dev->api;
    if (api->set_brightness == NULL) {
        return -ENOTSUP;
    }
    return api->set_brightness(dev, led, 0u);
}

#ifdef __cplusplus
}
#endif

#endif /* DEVICE_LED_H_ */
