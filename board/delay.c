/**
  ******************************************************************************
  * @file    delay.c
  * @brief   毫秒级延时的当前实现（HAL_Delay 忙等，见 delay.h 的说明）
  ******************************************************************************
  */

#include "stm32f4xx_hal.h"

#include "board/delay.h"

void Delay_Ms(uint32_t ms)
{
    HAL_Delay(ms);
}
