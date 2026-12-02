/**
  ******************************************************************************
  * @file    gpio_stm32.h
  * @brief   STM32F4 gpio 驱动的实例配置类型
  *
  *          实例配置表（device/devices.c）需要知道这个结构体的布局，所以单独出一个
  *          头文件。Zephyr 里对应 drivers/gpio/gpio_stm32.h 的位置。
  ******************************************************************************
  */

#ifndef DEVICE_GPIO_STM32_H_
#define DEVICE_GPIO_STM32_H_

#include "stm32f4xx_hal.h"

#include "device/gpio/gpio.h"

#ifdef __cplusplus
extern "C" {
#endif

/** 每个 gpio 设备实例的常量配置 */
struct gpio_stm32_config {
    GPIO_TypeDef *port;      /* 端口基址，例如 GPIOF */
    uint32_t      clk_bit;   /* RCC->AHB1ENR 里对应端口的使能位，例如 RCC_AHB1ENR_GPIOFEN */
};

/** 驱动导出的 API 表与初始化函数 */
extern const struct gpio_driver_api gpio_stm32_api;
int gpio_stm32_init(const struct device *dev);

#ifdef __cplusplus
}
#endif

#endif /* DEVICE_GPIO_STM32_H_ */
