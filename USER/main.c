/**
  ******************************************************************************
  * @file    main.c
  * @brief   uC/OS-II + LED 闪烁（单任务）
  *
  *          平台：星火一号 STM32F407ZGTx（Cortex-M4 @ 168MHz）
  *          原平台：野火 STM32F103（Cortex-M3 @ 72MHz）
  *
  *          移植要点：
  *            - 单片机 F103 -> F407，标准外设库(SPL) -> HAL
  *            - uC/OS-II 内核不用改，移植层 os_cpu_a.asm 换成 GCC 版 os_cpu_a.S
  *            - 节拍源仍是 SysTick，1ms 一个 tick
  ******************************************************************************
  */

#include "includes.h"

static OS_STK startup_task_stk[STARTUP_TASK_STK_SIZE];   /* LED 任务栈 */

int main(void)
{
    BSP_Init();                 /* 时钟 / SysTick / LED 端口 */

    OSInit();                   /* uC/OS-II 初始化 */

    OSTaskCreate(Task_LED,
                 (void *)0,
                 &startup_task_stk[STARTUP_TASK_STK_SIZE - 1],
                 STARTUP_TASK_PRIO);

    OSStart();                  /* 启动多任务调度，永不返回 */

    return 0;
}
