/**
  ******************************************************************************
  * @file    delay.h
  * @brief   毫秒级延时（驱动里的"等器件准备好"用它）
  *
  *          为什么要有这一层：驱动初始化与采样之间都要等几十毫秒（AHT21 转换 90 ms、
  *          ICM-20608 复位 100 ms），但驱动的等待方式和当前是否跑着 uC/OS-II 有关：
  *
  *            - 启动阶段（OSStart() 之前）：调度器没跑，只能用 HAL_Delay() 忙等；
  *            - 任务态：应让出 CPU（OSTimeDly），否则低优先级任务与空闲任务被堵住。
  *
  *          现在只有启动阶段（设备初始化）用到它，所以实现就是 HAL_Delay()。
  *          等采样任务写出来时把 Delay_Ms() 改成"OSRunning 则 OSTimeDly"即可，
  *          所有驱动不用动。这一步记在 dev/plans/datalogger.md 的已知风险里。
  ******************************************************************************
  */

#ifndef BOARD_DELAY_H_
#define BOARD_DELAY_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 延时 ms 毫秒 */
void Delay_Ms(uint32_t ms);

#ifdef __cplusplus
}
#endif

#endif /* BOARD_DELAY_H_ */
