/**
  ******************************************************************************
  * @file    main.c
  * @brief   uC/OS-II 双任务：LED 效果 + 按键控制
  *
  *          平台：星火一号 STM32F407ZGTx（Cortex-M4 @ 168MHz）
  *          原平台：野火 STM32F103（Cortex-M3 @ 72MHz）
  *
  *          启动流程（设备初始化按级别插入，对应 Zephyr 的 PRE_KERNEL/POST_KERNEL）：
  *            BSP_Init()                       时钟 168MHz / SysTick 1ms / 按键 GPIO
  *            device_init_level(PRE_KERNEL)    不依赖内核对象的设备：GPIO 端口、LED
  *            OSInit()                         uC/OS-II 初始化
  *            App_Init()                       创建互斥量
  *            device_init_level(POST_KERNEL)   需要内核对象的设备（当前没有）
  *            device_init_level(APPLICATION)   启动调度器之前（当前没有）
  *            OSTaskCreate x2                  建 LED 任务、按键任务
  *            OSStart()                        启动调度，永不返回
  ******************************************************************************
  */

#include "includes.h"

#include "device/device.h"

static OS_STK led_task_stk[LED_TASK_STK_SIZE];
static OS_STK key_task_stk[KEY_TASK_STK_SIZE];

int main(void)
{
    BSP_Init();                 /* 时钟 / SysTick / 按键端口（LED 端口交给设备框架） */

    /* 不依赖 uC/OS-II 对象的设备：GPIO 端口先于它的使用者初始化 */
    (void)device_init_level(DEVICE_LEVEL_PRE_KERNEL);

    OSInit();                   /* uC/OS-II 初始化 */

    App_Init();                 /* 创建互斥量：必须在 OSInit() 之后 */

    /* 需要 OSInit() 建好的内核对象的设备（信号量、互斥量等），当前没有 */
    (void)device_init_level(DEVICE_LEVEL_POST_KERNEL);
    (void)device_init_level(DEVICE_LEVEL_APPLICATION);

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
