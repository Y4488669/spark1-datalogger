/**
  ******************************************************************************
  * @file    clock.h
  * @brief   星火一号系统时钟配置
  ******************************************************************************
  */

#ifndef __CLOCK_H
#define __CLOCK_H

#ifdef __cplusplus
extern "C" {
#endif

/** 目标主频：168MHz（HSE 8MHz -> PLL -> SYSCLK 168MHz） */
#define CLOCK_SYSCLK_HZ     168000000U

void SystemClock_Config(void);

#ifdef __cplusplus
}
#endif

#endif /* __CLOCK_H */
