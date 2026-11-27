/**
  ******************************************************************************
  * @file    led.h
  * @brief   星火一号板载 RGB LED 驱动（共阳，低电平点亮）
  *
  *          硬件连接（见《星火1号开发板原理图 V1.0》/ 用户手册 2.1 节）：
  *            PF12 -> LED_RED
  *            PF11 -> LED_BLUE
  *          RGB LED 为共阳接法：引脚输出低电平点亮，高电平熄灭。
  *
  *          原野火例程的 LED1/LED2/LED3 宏在这里被重新映射到本板实际引脚，
  *          同时保留 ON/OFF 语义（ON = 点亮）。
  ******************************************************************************
  */

#ifndef __LED_H
#define __LED_H

#include "stm32f4xx_hal.h"

/* 点亮/熄灭语义：1 = 点亮，0 = 熄灭（内部按共阳低电平处理） */
#define ON   1
#define OFF  0

/* 灯编号 -> 引脚 */
#define LED_R_PIN     GPIO_PIN_12   /* 红色，PF12 */
#define LED_B_PIN     GPIO_PIN_11   /* 蓝色，PF11 */
#define LED_GPIO_PORT GPIOF

/* 用 do{...}while(0) 包裹，避免裸 if/else 宏在复杂语句里出错 */
#define LED_R(a)   do { if (a) HAL_GPIO_WritePin(LED_GPIO_PORT, LED_R_PIN, GPIO_PIN_RESET); \
                         else  HAL_GPIO_WritePin(LED_GPIO_PORT, LED_R_PIN, GPIO_PIN_SET);   \
                    } while (0)

#define LED_B(a)   do { if (a) HAL_GPIO_WritePin(LED_GPIO_PORT, LED_B_PIN, GPIO_PIN_RESET); \
                         else  HAL_GPIO_WritePin(LED_GPIO_PORT, LED_B_PIN, GPIO_PIN_SET);   \
                    } while (0)

/* 兼容原例程命名：LED1 = 红色，LED2 = 蓝色，LED3 = 红蓝同时 */
#define LED1(a)    LED_R(a)
#define LED2(a)    LED_B(a)
#define LED3(a)    do { LED_R(a); LED_B(a); } while (0)

void LED_GPIO_Config(void);

#endif /* __LED_H */
