/**
  ******************************************************************************
  * @file    main.c
  * @brief   uC/OS-II 双任务：LED 效果 + 按键控制
  *
  *          平台：星火一号 STM32F407ZGTx（Cortex-M4 @ 168MHz）
  *          原平台：野火 STM32F103（Cortex-M3 @ 72MHz）
  *
  *          启动顺序变成“逐级跑初始化”，每一级里注册了什么不在这里体现：
  *
  *            Board_Init()                       EARLY → PRE_KERNEL_2 三级
  *                                                 （HAL、时钟、节拍、按键端口、GPIO/LED 设备）
  *            OSInit()                           uC/OS-II 初始化
  *            sys_init_run_level(POST_KERNEL)    需要内核对象的条目（App 的互斥量）
  *            sys_init_run_level(APPLICATION)    依赖前面几级的条目（当前没有）
  *            OSTaskCreate x2                    建 LED 任务、按键任务
  *            OSStart()                          启动调度，永不返回
  ******************************************************************************
  */

#include "includes.h"

#include "core/init.h"

static OS_STK led_task_stk[LED_TASK_STK_SIZE];
static OS_STK key_task_stk[KEY_TASK_STK_SIZE];

int main(void)
{
    Board_Init();               /* 板级与设备：EARLY 到 PRE_KERNEL_2 */

    OSInit();                   /* uC/OS-II 初始化 */

    /* OSInit() 之后才能创建互斥量，所以这一级放在这里 */
    (void)sys_init_run_level(INIT_LEVEL_POST_KERNEL);

    /* 启动调度器之前：可以用前面所有级别的成果 */
    (void)sys_init_run_level(INIT_LEVEL_APPLICATION);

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
