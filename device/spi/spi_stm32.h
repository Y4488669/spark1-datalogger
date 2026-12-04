/**
  ******************************************************************************
  * @file    spi_stm32.h
  * @brief   spi 子系统的 STM32F4 驱动（HAL 阻塞收发）
  ******************************************************************************
  */

#ifndef DEVICE_SPI_SPI_STM32_H_
#define DEVICE_SPI_SPI_STM32_H_

#include "device/spi/spi.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 每实例的常量配置 */
struct spi_stm32_config {
    struct spi_config_base base;
    void    *instance;          /* SPI_TypeDef * */
    uint32_t clk_bit;           /* RCC_APB1ENR_SPI2EN 之类 */
};

int spi_stm32_init(const struct device *dev);

extern const struct spi_driver_api spi_stm32_api;

#ifdef __cplusplus
}
#endif

#endif /* DEVICE_SPI_SPI_STM32_H_ */
