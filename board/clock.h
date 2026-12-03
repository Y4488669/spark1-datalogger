/**
  ******************************************************************************
  * @file    clock.h
  * @brief   星火一号系统时钟配置
  ******************************************************************************
  */

#ifndef BOARD_CLOCK_H_
#define BOARD_CLOCK_H_

#ifdef __cplusplus
extern "C" {
#endif

/** 目标主频：168MHz（HSE 8MHz -> PLL -> SYSCLK 168MHz） */
#define CLOCK_SYSCLK_HZ     168000000U

void SystemClock_Config(void);

#ifdef __cplusplus
}
#endif

#endif /* BOARD_CLOCK_H_ */
