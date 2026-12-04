/**
  ******************************************************************************
  * @file    dwt.h
  * @brief   DWT 周期计数器：亚毫秒时间基准
  *
  *          uC/OS-II 的节拍是 1 ms，做 200 Hz（5 ms）采样时靠节拍无法把间隔做准：
  *          节拍只保证"不早于"，一次 OSTimeDly(1) 的实际睡眠可能是 1~2 ms。
  *          所以采样任务用 DWT->CYCCNT 做截止时间，节拍只用来粗睡。
  *
  *          只有一个所有者：DWT_Init() 幂等，软 I²C 与采样任务都调它，
  *          第一次调用后就不再清零计数器（清零会让别处的截止时间错位）。
  ******************************************************************************
  */

#ifndef BOARD_DWT_H_
#define BOARD_DWT_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 使能周期计数器（幂等；第一次调用时清零） */
void DWT_Init(void);

/** @brief 每微秒多少个周期（168 MHz 下为 168） */
uint32_t DWT_CyclesPerUs(void);

/** @brief 当前周期数（32 位，168 MHz 下约 25.5 秒回绕一次；用无符号差值比较） */
uint32_t DWT_NowCycles(void);

#ifdef __cplusplus
}
#endif

#endif /* BOARD_DWT_H_ */
