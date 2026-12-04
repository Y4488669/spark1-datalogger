/**
  ******************************************************************************
  * @file    devices.h
  * @brief   星火一号的设备声明
  *
  *          应用代码通过这里拿到设备指针，编译期解析，不经过设备名字查找。
  *          对应 Zephyr 里 DEVICE_DT_GET(DT_NODELABEL(...)) 的位置。
  ******************************************************************************
  */

#ifndef DEVICE_DEVICES_H_
#define DEVICE_DEVICES_H_

#include "device/device.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 端口 */
DEVICE_DECLARE(dev_gpiof);
DEVICE_DECLARE(dev_gpioc);
DEVICE_DECLARE(dev_gpiob);  /* SPI2 的片选 PB12 */

/* SPI 与板载 SPI Flash */
DEVICE_DECLARE(dev_spi2);   /* SCK=PB13 MISO=PC2 MOSI=PC3，CS=PB12 */
DEVICE_DECLARE(dev_w25q);   /* W25Q64，8 MB */

/* 软 I²C 总线 */
DEVICE_DECLARE(dev_gpioe);
DEVICE_DECLARE(dev_i2c2);   /* PF1=SCL / PF0=SDA：AP3216C@0x1E、ICM-20608@0x68 */
DEVICE_DECLARE(dev_i2c3);   /* PE0=SCL / PE1=SDA：AHT21@0x38 */

/* 传感器（I²C 从机，走 sensor 子系统的 v1 接口） */
DEVICE_DECLARE(dev_icm20608);   /* 六轴 IMU，I²C2 @0x68 */
DEVICE_DECLARE(dev_ap3216c);    /* 光照/红外/接近，I²C2 @0x1E */
DEVICE_DECLARE(dev_aht21);      /* 温湿度，I²C3 @0x38 */

/* 显示屏（FSMC 8 位并口） */
DEVICE_DECLARE(dev_lcd);        /* ST7789V3 240×240 */

/* 板载 RGB LED（共阳，低电平点亮） */
DEVICE_DECLARE(dev_led_red);
DEVICE_DECLARE(dev_led_blue);

#ifdef __cplusplus
}
#endif

#endif /* DEVICE_DEVICES_H_ */
