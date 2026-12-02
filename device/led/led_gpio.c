/**
  ******************************************************************************
  * @file    led_gpio.c
  * @brief   用 gpio 引脚实现的 led 驱动
  *
  *          层次与 Zephyr 的 drivers/led/led_gpio.c 相同：led 驱动不碰寄存器，
  *          只调用 gpio 子系统的 API，所以它既不知道端口也不知道有效电平极性，
  *          这两件事都在配置表里（DEV-04.4）。
  ******************************************************************************
  */

#include "device/led/led_gpio.h"

static int led_gpio_set_brightness(const struct device *dev, uint32_t led, uint8_t value)
{
    const struct led_gpio_config *cfg = (const struct led_gpio_config *)dev->config;
    const struct led_gpio_cfg_entry *entry;
    int level;

    if (cfg == NULL || cfg->leds == NULL) {
        return -EINVAL;
    }
    if (led >= cfg->num_leds) {
        return -EINVAL;                  /* 通道越界（DEV-04.2） */
    }

    entry = &cfg->leds[led];
    level = (value > 0u) ? 1 : 0;
    if (entry->active_low) {
        level = !level;                  /* 共阳：逻辑亮对应低电平（DEV-04.3） */
    }

    return gpio_pin_set(entry->gpio, entry->pin, level);
}

/**
  * @brief 把每个通道配置成输出并先熄灭
  */
int led_gpio_init(const struct device *dev)
{
    const struct led_gpio_config *cfg = (const struct led_gpio_config *)dev->config;
    int rc;

    if (cfg == NULL || cfg->leds == NULL) {
        return -EINVAL;
    }

    for (size_t i = 0; i < cfg->num_leds; i++) {
        rc = gpio_pin_configure(cfg->leds[i].gpio, cfg->leds[i].pin, GPIO_OUTPUT);
        if (rc != 0) {
            return rc;
        }
        rc = led_gpio_set_brightness(dev, (uint32_t)i, 0u);   /* 上电先全灭 */
        if (rc != 0) {
            return rc;
        }
    }

    return 0;
}

const struct led_driver_api led_gpio_api = {
    .set_brightness = led_gpio_set_brightness,
};
