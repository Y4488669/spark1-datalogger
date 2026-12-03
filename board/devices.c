/**
  ******************************************************************************
  * @file    devices.c
  * @brief   星火一号的硬件实例配置表
  *
  *          这个文件相当于 Zephyr 里由 devicetree 生成的那一层：把"板子上有什么"
  *          写成常量，驱动代码只解释它，不写死引脚。
  *
  *          改接线时只改这里（按键引脚另见 board/key.h，两者必须一致，见 DEV-09.3）。
  *
  *          名字用的是宏 DEVICE_DEFINE 的第一个参数，这个名字同时也是 C 标识符，
  *          所以其他文件要通过 device/devices.h 里的 extern 声明来用它。
  ******************************************************************************
  */

#include "stm32f4xx_hal.h"

#include "board/devices.h"

#include "device/device.h"
#include "device/gpio/gpio.h"
#include "device/led/led.h"
#include "device/gpio/gpio_stm32.h"   /* struct gpio_stm32_config + 驱动的 api/init */
#include "device/led/led_gpio.h"     /* struct led_gpio_config   + 驱动的 api/init */
#include "device/i2c/i2c_gpio.h"     /* struct i2c_gpio_config   + 驱动的 api/init */

/* ---------------------------------------------------------------- GPIO 端口 */
/* 星火一号的 RGB LED 在 GPIOF，按键在 GPIOC（按键仍走 board/key.c） */
static const struct gpio_stm32_config gpiof_config = {
    .port    = GPIOF,
    .clk_bit = RCC_AHB1ENR_GPIOFEN,
};

static const struct gpio_stm32_config gpioc_config = {
    .port    = GPIOC,
    .clk_bit = RCC_AHB1ENR_GPIOCEN,
};

/* 优先级与 board/board.c 的优先级表一致：端口 20，用端口的 led 40。
 * 顺序由链接器按 (级别, 优先级) 排好，不靠这里的书写次序。 */
DEVICE_DEFINE(dev_gpiof, "GPIOF", gpio_stm32_init, NULL, &gpiof_config,
              PRE_KERNEL_1, 20, &gpio_stm32_api);

DEVICE_DEFINE(dev_gpioc, "GPIOC", gpio_stm32_init, NULL, &gpioc_config,
              PRE_KERNEL_1, 20, &gpio_stm32_api);

/* 软 I²C 用的两个端口：I²C2 在 PF0/PF1，AHT21 专用的 I²C3 在 PE0/PE1 */
static const struct gpio_stm32_config gpioe_config = {
    .port    = GPIOE,
    .clk_bit = RCC_AHB1ENR_GPIOEEN,
};

DEVICE_DEFINE(dev_gpioe, "GPIOE", gpio_stm32_init, NULL, &gpioe_config,
              PRE_KERNEL_1, 20, &gpio_stm32_api);

/* ---------------------------------------------------------------- RGB LED */
/* 星火一号：共阳接法，低电平点亮；PF12 = 红，PF11 = 蓝 */
static const struct led_gpio_cfg_entry led_red_entries[] = {
    { .gpio = DEVICE_GET(dev_gpiof), .pin = (1u << 12), .active_low = true },
};

static const struct led_gpio_config led_red_config = {
    .num_leds = sizeof(led_red_entries) / sizeof(led_red_entries[0]),
    .leds     = led_red_entries,
};

static const struct led_gpio_cfg_entry led_blue_entries[] = {
    { .gpio = DEVICE_GET(dev_gpiof), .pin = (1u << 11), .active_low = true },
};

static const struct led_gpio_config led_blue_config = {
    .num_leds = sizeof(led_blue_entries) / sizeof(led_blue_entries[0]),
    .leds     = led_blue_entries,
};

DEVICE_DEFINE(dev_led_red, "LED_RED", led_gpio_init, NULL, &led_red_config,
              PRE_KERNEL_1, 40, &led_gpio_api);

DEVICE_DEFINE(dev_led_blue, "LED_BLUE", led_gpio_init, NULL, &led_blue_config,
              PRE_KERNEL_1, 40, &led_gpio_api);

/* ---------------------------------------------------------------- 软 I²C 总线 */
/* 半周期延时按 100 kHz 算：10 µs / 2 = 5000 ns。
 * 引脚极性无关，两根线都是开漏 + 上拉，由驱动配置。 */
#define I2C_HALF_PERIOD_NS(clock_hz)   (500000000u / (clock_hz))

static const struct i2c_gpio_config i2c2_config = {
    .base = { .clock_hz = 100000u },
    .gpio = DEVICE_GET(dev_gpiof),
    .scl  = (1u << 1),                  /* PF1 */
    .sda  = (1u << 0),                  /* PF0 */
    .half_period_ns = I2C_HALF_PERIOD_NS(100000u),
};

static const struct i2c_gpio_config i2c3_config = {
    .base = { .clock_hz = 100000u },
    .gpio = DEVICE_GET(dev_gpioe),
    .scl  = (1u << 0),                  /* PE0 */
    .sda  = (1u << 1),                  /* PE1 */
    .half_period_ns = I2C_HALF_PERIOD_NS(100000u),
};

/* I²C 设备排在端口（20）之后、LED（40）之前：它们依赖端口时钟 */
DEVICE_DEFINE(dev_i2c2, "I2C2", i2c_gpio_init, NULL, &i2c2_config,
              PRE_KERNEL_1, 30, &i2c_gpio_api);

DEVICE_DEFINE(dev_i2c3, "I2C3", i2c_gpio_init, NULL, &i2c3_config,
              PRE_KERNEL_1, 30, &i2c_gpio_api);
