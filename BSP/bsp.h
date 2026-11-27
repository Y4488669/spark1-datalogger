/**
  ******************************************************************************
  * @file    bsp.h
  * @brief   星火一号 (STM32F407ZGTx) 板级支持包
  ******************************************************************************
  */

#ifndef __BSP_H
#define __BSP_H

#include "stm32f4xx_hal.h"

#ifdef __cplusplus
extern "C" {
#endif

void BSP_Init(void);
void SysTick_init(void);
void Error_Handler(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_H */
