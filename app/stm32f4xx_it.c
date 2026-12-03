/**
  ******************************************************************************
  * @file    stm32f4xx_it.c
  * @brief   Cortex-M4 异常处理
  *
  *          - SysTick_Handler : 给 uC/OS-II 提供节拍（OS_TICKS_PER_SEC = 1000Hz）
  *          - PendSV_Handler  : 上下文切换，由 uCOS-II/Ports/os_cpu_a.S 里的
  *                              OS_CPU_PendSVHandler 强符号接管，这里不再定义
  *          - SVC_Handler     : uC/OS-II 不使用 SVC，保持默认（死循环）
  ******************************************************************************
  */

#include "includes.h"

/**
  * @brief  SysTick 中断：uC/OS-II 时钟节拍
  * @note   顺序必须是 OSIntEnter() -> OSTimeTick() -> OSIntExit()，
  *         OSIntExit() 里会判断是否需要在本中断返回时切换任务（触发 PendSV）。
  *         HAL_IncTick() 只是让 HAL_GetTick()/HAL_Delay() 保持可用，可去掉。
  */
void SysTick_Handler(void)
{
    HAL_IncTick();

    OSIntEnter();
    OSTimeTick();
    OSIntExit();
}

/**
  * @brief  硬件错误：死循环，方便调试器停下时查看现场
  */
void HardFault_Handler(void)
{
    while (1)
    {
    }
}

/**
  * @brief  内存管理错误
  */
void MemManage_Handler(void)
{
    while (1)
    {
    }
}

/**
  * @brief  总线错误
  */
void BusFault_Handler(void)
{
    while (1)
    {
    }
}

/**
  * @brief  用法错误
  */
void UsageFault_Handler(void)
{
    while (1)
    {
    }
}

/**
  * @brief  不可屏蔽中断
  */
void NMI_Handler(void)
{
}
