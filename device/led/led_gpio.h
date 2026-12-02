/**
  ******************************************************************************
  * @file    led_gpio.h
  * @brief   用 gpio 引脚实现的 led 驱动的实例配置类型
  *
  *          实例配置表（device/devices.c）需要知道这些结构体的布局。
  ******************************************************************************
  */

#ifndef DEVICE_LED_GPIO_H_
#define DEVICE_LED_GPIO_H_

#include "device/led/led.h"
#include "device/gpio/gpio.h"

#ifdef __cplusplus
extern "C" {
#endif

/** 一个逻辑通道：挂在哪个 gpio 设备上、哪个引脚、是否低电平点亮 */
struct led_gpio_cfg_entry {
    const struct device *gpio;
    gpio_pin_t           pin;
    bool                 active_low;
};

/** 每个 led 设备实例的常量配置 */
struct led_gpio_config {
    size_t                           num_leds;
    const struct led_gpio_cfg_entry *leds;
};

/** 驱动导出的 API 表与初始化函数 */
extern const struct led_driver_api led_gpio_api;
int led_gpio_init(const struct device *dev);

#ifdef __cplusplus
}
#endif

#endif /* DEVICE_LED_GPIO_H_ */
