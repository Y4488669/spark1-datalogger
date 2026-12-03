/**
  ******************************************************************************
  * @file    i2c.h
  * @brief   i2c 子系统 API（照 Zephyr v1 的 i2c.h 命名，不实现 rtio/异步）
  *
  *          只提供本项目用得到的部分：按寄存器读写、连续块读写、探测。
  *          软 I²C 驱动见 device/i2c/i2c_gpio.c。
  ******************************************************************************
  */

#ifndef DEVICE_I2C_H_
#define DEVICE_I2C_H_

#include <errno.h>
#include <stdint.h>

#include "device/device.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef uint16_t i2c_addr_t;

/** i2c 设备的配置基类。各驱动把自己的配置结构体放成它的第一个成员 */
struct i2c_config_base {
    uint32_t clock_hz;      /* 总线频率，软 I²C 用它算半周期延时 */
};

/** 驱动要实现的函数 */
struct i2c_driver_api {
    /** 写：addr 设备地址（7 位，不含读写位），buf/len 为要写的字节 */
    int (*write)(const struct device *dev, i2c_addr_t addr,
                 const uint8_t *buf, size_t len);
    /** 读 */
    int (*read)(const struct device *dev, i2c_addr_t addr,
                uint8_t *buf, size_t len);
};

/* ---------------------------------------------------------------- 包装函数 */
/* 参数非法或驱动未实现时返回 -ENOTSUP / -EINVAL，不崩溃（与 gpio 子系统一致） */

static inline int i2c_write(const struct device *dev, i2c_addr_t addr,
                            const uint8_t *buf, size_t len)
{
    const struct i2c_driver_api *api;

    if (dev == NULL || dev->api == NULL || buf == NULL) {
        return -ENOTSUP;
    }
    api = (const struct i2c_driver_api *)dev->api;
    if (api->write == NULL) {
        return -ENOTSUP;
    }
    return api->write(dev, addr, buf, len);
}

static inline int i2c_read(const struct device *dev, i2c_addr_t addr,
                           uint8_t *buf, size_t len)
{
    const struct i2c_driver_api *api;

    if (dev == NULL || dev->api == NULL || buf == NULL) {
        return -ENOTSUP;
    }
    api = (const struct i2c_driver_api *)dev->api;
    if (api->read == NULL) {
        return -ENOTSUP;
    }
    return api->read(dev, addr, buf, len);
}

/** @brief 写一个寄存器：先发寄存器号，再发数据（同一事务内） */
int i2c_reg_write_byte(const struct device *dev, i2c_addr_t addr,
                       uint8_t reg, uint8_t value);

/** @brief 读一个寄存器：先写寄存器号，再重复起始读 1 字节 */
int i2c_reg_read_byte(const struct device *dev, i2c_addr_t addr,
                      uint8_t reg, uint8_t *value);

/** @brief 从 reg 开始连续读 len 字节 */
int i2c_burst_read(const struct device *dev, i2c_addr_t addr,
                   uint8_t reg, uint8_t *buf, size_t len);

/**
  * @brief 探测地址上是否有设备应答
  * @return 0 有应答；-EIO 无应答
  */
int i2c_probe(const struct device *dev, i2c_addr_t addr);

/**
  * @brief 扫描总线并把结果写进 found[]（7 位地址）
  * @return 发现的设备数
  */
size_t i2c_scan(const struct device *dev, uint8_t *found, size_t max);

#ifdef __cplusplus
}
#endif

#endif /* DEVICE_I2C_H_ */
