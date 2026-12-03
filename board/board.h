/**
  ******************************************************************************
  * @file    board.h
  * @brief   星火一号板级支持：启动入口与公共错误处理
  *
  *          取代原来的 BSP/ 层。板级只放"这块板子特有"的东西：
  *          时钟、按键引脚、设备实例表（board/devices.c）。
  *          与板子无关的设备框架与驱动在 device/ 下。
  ******************************************************************************
  */

#ifndef BOARD_H_
#define BOARD_H_

#include "stm32f4xx_hal.h"

#ifdef __cplusplus
extern "C" {
#endif

/** 跑完 OSInit() 之前的三个初始化级别（EARLY → PRE_KERNEL_2） */
void Board_Init(void);

/** HAL 初始化失败时进入死循环，便于调试器定位 */
void Error_Handler(void);

#ifdef __cplusplus
}
#endif

#endif /* BOARD_H_ */
