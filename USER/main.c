/**
  ******************************************************************************
  * @file    main.c
  * @brief   uC/OS-II 双任务：LED 效果 + 按键控制
  *
  *          平台：星火一号 STM32F407ZGTx（Cortex-M4 @ 168MHz）
  *          原平台：野火 STM32F103（Cortex-M3 @ 72MHz）
  *
  *          启动流程：
  *            BSP_Init()            时钟 168MHz / SysTick 1ms / LED / 按键 GPIO
  *            OSInit()              uC/OS-II 初始化（先建好事件控制块空闲链）
  *            App_Init()            创建互斥量（依赖 OSInit 已建好 OSEventFreeList）
  *            OSTaskCreate x2       建 LED 任务、按键任务
  *            OSStart()             启动调度，永不返回
  ******************************************************************************
  */

#include "includes.h"

static OS_STK led_task_stk[LED_TASK_STK_SIZE];
static OS_STK key_task_stk[KEY_TASK_STK_SIZE];

int main(void)
{
    BSP_Init();                 /* 时钟 / SysTick / LED 端口 / 按键端口 */

    OSInit();                   /* uC/OS-II 初始化 */

    App_Init();                 /* 创建互斥量：必须在 OSInit() 之后（要用它建的事件空闲链） */

    OSTaskCreate(Task_LED,
                 (void *)0,
                 &led_task_stk[LED_TASK_STK_SIZE - 1],
                 LED_TASK_PRIO);

    OSTaskCreate(Task_KEY,
                 (void *)0,
                 &key_task_stk[KEY_TASK_STK_SIZE - 1],
                 KEY_TASK_PRIO);

    OSStart();                  /* 启动多任务调度，永不返回 */

    return 0;
}
