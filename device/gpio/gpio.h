/**
  ******************************************************************************
  * @file    gpio.h
  * @brief   gpio 子系统 API
  *
  *          应用代码只调用 gpio_pin_configure()/set()/get()，由 api 指针转到具体驱动。
  *          驱动只实现结构体里的函数，不需要知道有哪些实例。
  ******************************************************************************
  */

#ifndef DEVICE_GPIO_H_
#define DEVICE_GPIO_H_

#include <errno.h>

#include "device/device.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef uint32_t gpio_pin_t;
typedef uint32_t gpio_flags_t;

/** 方向：必须选一个 */
#define GPIO_INPUT              (0u << 0)
#define GPIO_OUTPUT             (1u << 0)

/** 输出类型：默认推挽，置此位改开漏（软 I²C 用，写 1 = 释放总线） */
#define GPIO_OPEN_DRAIN         (1u << 3)

/** 上下拉：最多选一个 */
#define GPIO_PULL_NONE          (0u << 4)
#define GPIO_PULL_UP            (1u << 4)
#define GPIO_PULL_DOWN          (1u << 5)

/** 驱动要实现的函数。顺序与语义固定，新增成员只能往后加 */
struct gpio_driver_api {
    int (*configure)(const struct device *dev, gpio_pin_t pin, gpio_flags_t flags);
    int (*set)(const struct device *dev, gpio_pin_t pin, int value);  /* 1 = 高电平 */
    int (*get)(const struct device *dev, gpio_pin_t pin);             /* 0/1 */
};

/**
  * @brief 配置引脚方向与上下拉
  * @param flags GPIO_INPUT/GPIO_OUTPUT 加 GPIO_PULL_NONE/UP/DOWN
  * @return 0 成功；-ENOTSUP 驱动未实现；-EINVAL 参数非法
  */
static inline int gpio_pin_configure(const struct device *dev, gpio_pin_t pin,
                                     gpio_flags_t flags)
{
    const struct gpio_driver_api *api;

    if (dev == NULL || dev->api == NULL) {
        return -ENOTSUP;
    }
    api = (const struct gpio_driver_api *)dev->api;
    if (api->configure == NULL) {
        return -ENOTSUP;
    }
    return api->configure(dev, pin, flags);
}

/**
  * @brief 写引脚电平
  * @param value 1 输出高电平，0 输出低电平（电气电平，不做有效电平翻转）
  */
static inline int gpio_pin_set(const struct device *dev, gpio_pin_t pin, int value)
{
    const struct gpio_driver_api *api;

    if (dev == NULL || dev->api == NULL) {
        return -ENOTSUP;
    }
    api = (const struct gpio_driver_api *)dev->api;
    if (api->set == NULL) {
        return -ENOTSUP;
    }
    return api->set(dev, pin, value);
}

/** @brief 读引脚电平，返回 0 或 1；驱动未实现时返回 -ENOTSUP */
static inline int gpio_pin_get(const struct device *dev, gpio_pin_t pin)
{
    const struct gpio_driver_api *api;

    if (dev == NULL || dev->api == NULL) {
        return -ENOTSUP;
    }
    api = (const struct gpio_driver_api *)dev->api;
    if (api->get == NULL) {
        return -ENOTSUP;
    }
    return api->get(dev, pin);
}

#ifdef __cplusplus
}
#endif

#endif /* DEVICE_GPIO_H_ */
