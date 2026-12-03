/**
  ******************************************************************************
  * @file    aht21.h
  * @brief   AHT21 温湿度传感器（AHT20 寄存器协议）
  *
  *          照 Zephyr 侧 spark1_periph/src/aht21.c 写，接口改成 sensor 子系统 v1。
  *
  *          协议要点：
  *            0x71       读状态（bit7 忙、bit4:3 已标定）
  *            0xBE 08 00 初始化（标定位没置上时）
  *            0xAC 33 00 触发一次转换，约 80 ms 后读 7 字节
  *            0xE1 08 00 退路：AHT10 的初始化命令（部分批次只认这个）
  *
  *          ⚠️ 转换要等 80~90 ms。这颗片按 1 Hz 采样，等待用 Delay_Ms()；
  *          等采样任务写出来时改成让出 CPU 的延时（见 board/delay.h）。
  ******************************************************************************
  */

#ifndef DEVICE_SENSOR_AHT21_H_
#define DEVICE_SENSOR_AHT21_H_

#include "device/device.h"
#include "device/i2c/i2c.h"
#include "device/sensor/sensor.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AHT21_CMD_STATUS      0x71u
#define AHT21_CMD_TRIGGER     0xACu
#define AHT21_CMD_INIT        0xBEu
#define AHT21_CMD_INIT_AHT10  0xE1u

#define AHT21_STATUS_BUSY     (1u << 7)
#define AHT21_STATUS_CAL      ((1u << 3) | (1u << 4))

#define AHT21_MEASURE_DELAY_MS   90u    /* 触发后等转换完成 */
#define AHT21_RETRY_DELAY_MS     40u    /* 还忙时再等一轮 */
#define AHT21_INIT_DELAY_MS      10u
#define AHT21_MEASURE_LEN        7u

/** @brief 每实例的常量配置 */
struct aht21_config {
    const struct device *i2c;
    i2c_addr_t           addr;      /* 7 位地址，固定 0x38 */
};

/** @brief 每实例的可变数据 */
struct aht21_data {
    uint8_t  status;                /* 最近一次状态字节 */
    uint8_t  cal_ok;                /* 标定位是否置上 */
    int32_t  temp_mc;               /* 最近一帧，毫摄氏度 */
    int32_t  hum_mppm;              /* 最近一帧，百万分之一（即 ppm，100 % = 1e8） */
};

int aht21_init(const struct device *dev);

extern const struct sensor_driver_api aht21_api;

#ifdef __cplusplus
}
#endif

#endif /* DEVICE_SENSOR_AHT21_H_ */
