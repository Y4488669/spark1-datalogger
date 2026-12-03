/**
  ******************************************************************************
  * @file    i2c_gpio.h
  * @brief   软件（位翻转）I²C 驱动的实例配置类型
  *
  *          两线都用开漏输出 + 上拉，因此可以随时读回引脚状态做应答检测。
  ******************************************************************************
  */

#ifndef DEVICE_I2C_GPIO_H_
#define DEVICE_I2C_GPIO_H_

#include "device/gpio/gpio.h"
#include "device/i2c/i2c.h"

#ifdef __cplusplus
extern "C" {
#endif

struct i2c_gpio_config {
    struct i2c_config_base base;   /* 必须放第一个成员 */
    const struct device *gpio;     /* 两根线所在的 gpio 设备 */
    gpio_pin_t scl;                /* SCL 引脚掩码 */
    gpio_pin_t sda;                /* SDA 引脚掩码 */
    uint32_t half_period_ns;       /* 半周期延时，由 clock_hz 算出 */
};

extern const struct i2c_driver_api i2c_gpio_api;
int i2c_gpio_init(const struct device *dev);

#ifdef __cplusplus
}
#endif

#endif /* DEVICE_I2C_GPIO_H_ */
