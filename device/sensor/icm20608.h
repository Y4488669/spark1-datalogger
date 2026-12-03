/**
  ******************************************************************************
  * @file    icm20608.h
  * @brief   InvenSense ICM-20608 六轴 IMU（加速度 + 陀螺 + 模温）
  *
  *          照 Zephyr 侧 spark1_periph/src/icm20608.c 的寄存器序列写，
  *          但接口改成 sensor 子系统 v1（sample_fetch + channel_get）。
  *
  *          寄存器映射沿用 MPU-6000/ICM-2060x 家族：
  *            0x1A CONFIG        数字低通
  *            0x1B GYRO_CONFIG   陀螺量程
  *            0x1C ACCEL_CONFIG  加速度量程
  *            0x3B..0x48         一次突发读 14 字节（ax ay az t gx gy gz）
  *            0x6B PWR_MGMT_1    复位与时钟源
  *            0x75 WHO_AM_I      应为 0xAE
  ******************************************************************************
  */

#ifndef DEVICE_SENSOR_ICM20608_H_
#define DEVICE_SENSOR_ICM20608_H_

#include "device/device.h"
#include "device/i2c/i2c.h"
#include "device/sensor/sensor.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------------------------------------------------------- 寄存器 */
#define ICM20608_REG_SMPLRT_DIV    0x19
#define ICM20608_REG_CONFIG        0x1A
#define ICM20608_REG_GYRO_CONFIG   0x1B
#define ICM20608_REG_ACCEL_CONFIG  0x1C
#define ICM20608_REG_ACCEL_XOUT_H  0x3B
#define ICM20608_REG_PWR_MGMT_1    0x6B
#define ICM20608_REG_WHO_AM_I      0x75

#define ICM20608_WHOAMI_EXPECTED   0xAE

/* PWR_MGMT_1 */
#define ICM20608_PWR_DEVICE_RESET  0x80    /* bit7：软件复位，自清 */
#define ICM20608_PWR_CLK_PLL       0x01    /* 时钟源用陀螺 X 轴 PLL */

/* CONFIG：DLPF_CFG=3 → 加速度 ~44 Hz、陀螺 ~42 Hz，够 200 Hz 采样的抗混叠 */
#define ICM20608_DLPF_CFG          0x03

/* GYRO_CONFIG 的 FS_SEL 段（bit4:3） */
#define ICM20608_GYRO_FS_250DPS    0x00
#define ICM20608_GYRO_FS_500DPS    0x08    /* FS_SEL=1，本项目用这个 */
#define ICM20608_GYRO_FS_1000DPS   0x10
#define ICM20608_GYRO_FS_2000DPS   0x18

/* ACCEL_CONFIG 的 AFS_SEL 段（bit4:3） */
#define ICM20608_ACCEL_FS_2G       0x00
#define ICM20608_ACCEL_FS_4G       0x08    /* AFS_SEL=1，本项目用这个 */
#define ICM20608_ACCEL_FS_8G       0x10
#define ICM20608_ACCEL_FS_16G      0x18

/* 一次突发读的长度：ax ay az t gx gy gz 各 2 字节，大端 */
#define ICM20608_DATA_LEN          14

/* ---------------------------------------------------------------- 每实例配置 */

/**
  * @brief 每个 ICM-20608 实例的常量配置
  * @note  量程与低通在这里定死（sensor v1 没有 attr_set，见
  *        docs/decisions/sensor-api-v1.md）。改量程要改 board/devices.c 重新编译。
  */
struct icm20608_config {
    const struct device *i2c;      /* 挂在哪条总线上 */
    i2c_addr_t           addr;     /* 7 位地址，AD0 接地 = 0x68 */
    uint8_t              accel_fs; /* ICM20608_ACCEL_FS_* */
    uint8_t              gyro_fs;  /* ICM20608_GYRO_FS_* */
    uint8_t              dlpf_cfg; /* 0..7 */
};

/** @brief 每个实例的可变数据 */
struct icm20608_data {
    int16_t accel_raw[3];          /* 最近一次 sample_fetch 的原始值 */
    int16_t gyro_raw[3];
    int16_t temp_raw;
    uint8_t whoami;                /* 初始化时读到的 WHO_AM_I，供排障 */
    /* 换算系数由 init 按实例配置算好，channel_get 直接用（不依赖实例序号） */
    float   accel_per_lsb;         /* (m/s²) / LSB */
    float   gyro_per_lsb;          /* (rad/s) / LSB */
};

/* ---------------------------------------------------------------- 驱动入口 */

/**
  * @brief 初始化：校验身份、软复位、配置量程与低通
  * @return 0 成功；I2C 失败返回负值；WHO_AM_I 不匹配只记录不失败
  *         （兼容国产替代片，Zephyr 侧同样处理）
  */
int icm20608_init(const struct device *dev);

/** @brief sensor 子系统 vtable */
extern const struct sensor_driver_api icm20608_api;

#ifdef __cplusplus
}
#endif

#endif /* DEVICE_SENSOR_ICM20608_H_ */
