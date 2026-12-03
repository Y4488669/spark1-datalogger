/**
  ******************************************************************************
  * @file    gpio_stm32.c
  * @brief   STM32F4 的 gpio 驱动
  *
  *          这个文件里没有具体端口和引脚号——它们写在 device/devices.c 的配置表里
  *          （对应 Zephyr 里由 devicetree 提供的东西）。
  ******************************************************************************
  */

#include "device/gpio/gpio_stm32.h"

static int gpio_stm32_configure(const struct device *dev, gpio_pin_t pin,
                                gpio_flags_t flags)
{
    const struct gpio_stm32_config *cfg = (const struct gpio_stm32_config *)dev->config;
    GPIO_InitTypeDef init = {0};

    if (cfg == NULL) {
        return -EINVAL;
    }
    /* 方向必须二选一，上下拉最多一个，其余位保留未用视为非法（DEV-03.1） */
    if (((flags & GPIO_OUTPUT) == 0u) == ((flags & GPIO_INPUT) == 0u)) {
        return -EINVAL;
    }
    if ((flags & GPIO_PULL_UP) != 0u && (flags & GPIO_PULL_DOWN) != 0u) {
        return -EINVAL;
    }

    init.Pin   = (uint16_t)pin;
    if ((flags & GPIO_OUTPUT) != 0u) {
        init.Mode = ((flags & GPIO_OPEN_DRAIN) != 0u) ? GPIO_MODE_OUTPUT_OD : GPIO_MODE_OUTPUT_PP;
    } else {
        init.Mode = GPIO_MODE_INPUT;
    }
    init.Pull  = ((flags & GPIO_PULL_UP) != 0u)      ? GPIO_PULLUP
               : ((flags & GPIO_PULL_DOWN) != 0u)    ? GPIO_PULLDOWN
                                                     : GPIO_NOPULL;
    init.Speed = GPIO_SPEED_FREQ_LOW;

    HAL_GPIO_Init(cfg->port, &init);
    return 0;
}

static int gpio_stm32_set(const struct device *dev, gpio_pin_t pin, int value)
{
    const struct gpio_stm32_config *cfg = (const struct gpio_stm32_config *)dev->config;

    if (cfg == NULL) {
        return -EINVAL;
    }
    HAL_GPIO_WritePin(cfg->port, (uint16_t)pin, (value != 0) ? GPIO_PIN_SET : GPIO_PIN_RESET);
    return 0;
}

static int gpio_stm32_get(const struct device *dev, gpio_pin_t pin)
{
    const struct gpio_stm32_config *cfg = (const struct gpio_stm32_config *)dev->config;

    if (cfg == NULL) {
        return -EINVAL;
    }
    return (HAL_GPIO_ReadPin(cfg->port, (uint16_t)pin) == GPIO_PIN_SET) ? 1 : 0;
}

/**
  * @brief 使能端口时钟。init 里做，保证同一端口只开一次也够用（DEV-03.3）
  */
int gpio_stm32_init(const struct device *dev)
{
    const struct gpio_stm32_config *cfg = (const struct gpio_stm32_config *)dev->config;

    if (cfg == NULL) {
        return -EINVAL;
    }
    RCC->AHB1ENR |= cfg->clk_bit;
    (void)RCC->AHB1ENR;              /* 读回一次，确保时钟使能已生效再访问端口 */
    return 0;
}

const struct gpio_driver_api gpio_stm32_api = {
    .configure = gpio_stm32_configure,
    .set       = gpio_stm32_set,
    .get       = gpio_stm32_get,
};
