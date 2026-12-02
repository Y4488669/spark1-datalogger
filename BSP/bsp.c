/**
  ******************************************************************************
  * @file    bsp.c
  * @brief   星火一号 (STM32F407ZGTx) 板级支持包：初始化时钟、SysTick 与 LED
  *
  *          对应原来的 F103 版本：
  *            原 BSP_Init() { SystemInit(); SysTick_init(); LED_GPIO_Config(); }
  *          移植后 SystemInit() 由启动文件完成（向量表 + 使能 FPU），
  *          时钟改为显式调用 HAL 版本的 SystemClock_Config()（HSE 8MHz -> 168MHz）。
  ******************************************************************************
  */

#include "includes.h"

/**
  * @brief  板级初始化：HAL -> 系统时钟 -> uC/OS-II 节拍 -> LED 端口
  * @note   必须在 OSInit()/OSStart() 之前调用
  */
void BSP_Init(void)
{
    HAL_Init();              /* HAL 基础初始化（NVIC 优先级分组 4、FLASH 预取、SysTick 1ms） */
    SystemClock_Config();    /* HSE 8MHz -> SYSCLK 168MHz，AHB 168M / APB1 42M / APB2 84M */
    SysTick_init();          /* 用 SysTick 给 uC/OS-II 提供 OS_TICKS_PER_SEC 节拍 */
    KEY_GPIO_Config();       /* 按键端口初始化（PC0 / PC1 / PC4 / PC5，输入上拉） */

    /* LED 端口的初始化已交给设备框架（device/devices.c 的 dev_gpiof 与 dev_led_red/blue），
     * 见 DEV-06：BSP 暂时保留按键部分，避免同一组引脚有两个初始化者。 */
}

/**
  * @brief  配置 SysTick 作为 uC/OS-II 的系统节拍
  * @note   SysTick_Config() 会把 SysTick 中断优先级设为最低，这样 uC/OS-II 的
  *         PendSV（同样最低优先级）不会被 SysTick 抢占，切换过程安全。
  *         168MHz / 1000Hz = 168000，远小于 24 位重装载上限 0xFFFFFF。
  */
void SysTick_init(void)
{
    SysTick_Config(SystemCoreClock / OS_TICKS_PER_SEC);
}

/**
  * @brief  错误处理：HAL 初始化失败时进入死循环（便于调试器定位）
  */
void Error_Handler(void)
{
    __disable_irq();
    while (1)
    {
    }
}
