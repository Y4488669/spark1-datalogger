/**
  ******************************************************************************
  * @file    ap3216c.h
  * @brief   AP3216C 环境光 / 红外 / 接近传感器
  *
  *          照 Zephyr 侧 spark1_periph/src/ap3216c.c 的寄存器序列与注意事项写，
  *          接口改成 sensor 子系统 v1。
  *
  *          ⚠️ 这颗片**不能用突发读**：同一时刻逐寄存器读回来是
  *          `00 00 08 00 07 00`，6 字节突发读却给出 `00 00 00 00 00 00`，
  *          或者把同一个 16 位字重复三次（于是 ALS/IR/PS 看起来一样）。
  *          同一条总线上的 ICM-20608 用 14 字节突发读完全正常，所以这是这颗片的
  *          特性，不是软 I²C 的局限。驱动因此逐寄存器读 0x0A..0x0F。
  ******************************************************************************
  */

#ifndef DEVICE_SENSOR_AP3216C_H_
#define DEVICE_SENSOR_AP3216C_H_

#include "device/device.h"
#include "device/i2c/i2c.h"
#include "device/sensor/sensor.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------------------------------------------------------- 寄存器 */
#define AP3216C_REG_SYSTEM            0x00
#define AP3216C_REG_INT_CLEAR         0x02
#define AP3216C_REG_IR_L              0x0A
#define AP3216C_DATA_REGS             6u    /* 0x0A..0x0F：IR、ALS、PS 各两字节 */

#define AP3216C_MODE_ALS_PS_IR        0x03  /* bit0 ALS，bit1 PS+IR */
#define AP3216C_SOFT_RESET            0x04  /* 写 SYSTEM 回到上电默认态 */
#define AP3216C_INT_CLEAR_MODE        0x01

/* 第一个 ALS 转换大约在使能后 100 ms 完成 */
#define AP3216C_SETTLE_MS             150u
#define AP3216C_RESET_DELAY_MS        20u

/* PS 数据：bit15 是物体检测标志，bit9:0 是接近量
 * ⚠️ 实测（2026-11-30）这颗片的物体检测标志一直是 0，即使 prox 到 911 也不置位。
 *    判断"有没有遮挡"只能看 prox 数值，不能依赖这个标志。 */
#define AP3216C_PS_OBJECT             (1u << 14)
#define AP3216C_PS_DATA_MASK          0x03FFu

/** @brief 每实例的常量配置 */
struct ap3216c_config {
    const struct device *i2c;
    i2c_addr_t           addr;      /* 7 位地址，固定 0x1E */
};

/** @brief 每实例的可变数据 */
struct ap3216c_data {
    uint16_t ir;
    uint16_t als;
    uint16_t prox;
    uint8_t  object_near;
    uint8_t  mode;                  /* 初始化时读回的模式寄存器，供排障 */
};

int ap3216c_init(const struct device *dev);

extern const struct sensor_driver_api ap3216c_api;

#ifdef __cplusplus
}
#endif

#endif /* DEVICE_SENSOR_AP3216C_H_ */
