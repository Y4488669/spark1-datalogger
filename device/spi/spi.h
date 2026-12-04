/**
  ******************************************************************************
  * @file    spi.h
  * @brief   spi 子系统 API（照 Zephyr SPI API 的最小子集）
  *
  *          只有同步收发：写一串、或者同时收发同长度。片选不在这里管——
  *          本工程的片选是普通 GPIO，由上位驱动（如 W25Q64）自己拉，
  *          这样"哪个脚是片选"只写在 board/devices.c 里。
  ******************************************************************************
  */

#ifndef DEVICE_SPI_SPI_H_
#define DEVICE_SPI_SPI_H_

#include <stddef.h>
#include <stdint.h>

#include "device/device.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 每实例的常量配置（各驱动自己解释） */
struct spi_config_base {
    uint32_t clock_hz;      /* 期望的 SCLK 频率，驱动按总线时钟取最接近的分频 */
};

typedef int (*spi_write_t)(const struct device *dev, const uint8_t *tx, size_t len);
typedef int (*spi_transceive_t)(const struct device *dev, const uint8_t *tx,
                                uint8_t *rx, size_t len);

struct spi_driver_api {
    spi_write_t      write;
    spi_transceive_t transceive;
};

/** @brief 写 len 个字节，丢掉 MISO */
static inline int spi_write(const struct device *dev, const uint8_t *tx, size_t len)
{
    const struct spi_driver_api *api;

    if ((dev == NULL) || (dev->api == NULL) || (tx == NULL) || (len == 0u)) {
        return -1;
    }
    api = (const struct spi_driver_api *)dev->api;
    return api->write(dev, tx, len);
}

/** @brief 同时收发 len 个字节（rx 为 NULL 时等同只写） */
static inline int spi_transceive(const struct device *dev, const uint8_t *tx,
                                 uint8_t *rx, size_t len)
{
    const struct spi_driver_api *api;

    if ((dev == NULL) || (dev->api == NULL) || (tx == NULL) || (len == 0u)) {
        return -1;
    }
    api = (const struct spi_driver_api *)dev->api;
    return api->transceive(dev, tx, rx, len);
}

#ifdef __cplusplus
}
#endif

#endif /* DEVICE_SPI_SPI_H_ */
