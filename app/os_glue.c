/**
  ******************************************************************************
  * @file    os_glue.c
  * @brief   内核相关的胶水：让 Delay_Ms() 在任务里让出 CPU
  *
  *          board/delay.c 里的 Delay_Ms_Os() 是弱符号（默认返回"没处理"，
  *          于是退回 HAL_Delay 忙等）。主固件在这里给出强符号：
  *          调度器跑起来之后用 OSTimeDly，调度器没跑（启动阶段）仍然忙等。
  *
  *          为什么必须区分：启动阶段（设备初始化）调用 OSTimeDly 会因为
  *          调度器未启动而挂死或返回 OS_ERR_*；任务态里忙等则会把低优先级
  *          任务和空闲任务一起堵住（AHT21 转换要等 90 ms）。
  *
  *          OSInit() 也注册在这里（PRE_KERNEL_1，优先级 5）：紧随时钟初始化、
  *          在 SysTick 开始计节拍之前把内核数据结构准备好。原先它在 main() 里
  *          裸调用，顺序靠调用者记得——违反"顺序靠注册"的约定。
  ******************************************************************************
  */

#include "includes.h"

#include "board/delay.h"
#include "core/init.h"

/* ---------------------------------------------------------------- 内核初始化 */

/**
  * @brief uC/OS-II 内核初始化（OSInit + 内部表）
  * @note  级别与优先级的理由：
  *          - 必须在 PRE_KERNEL_2 的设备条目之前，否则驱动的 OSMutexPend 会落在
  *            未初始化的内核上
  *          - 必须在 bsp_tick_init（同是 PRE_KERNEL_1，优先级 10）之前：
  *            SysTick_Config() 一调用，节拍中断就开始打 OSTimeTick()
  *          - 不依赖任何硬件，所以放在时钟（优先级 0）之后即可
  */
static int os_kernel_init(void)
{
    OSInit();
    return 0;
}
SYS_INIT(os_kernel_init, PRE_KERNEL_1, 5);

int Delay_Ms_Os(uint32_t ms)
{
    if (OSRunning == 0u) {
        return 0;               /* 调度器还没跑：交给 HAL_Delay() 忙等 */
    }
    if (ms == 0u) {
        return 1;
    }

    /* OSTimeDly 的单位是节拍；本工程 OS_TICKS_PER_SEC = 1000，1 拍 = 1 ms。
     * 超过 65535 拍的请求按上限截断（本工程最大等待是 AHT21 的 90 ms）。 */
    OSTimeDly((ms > 65535u) ? (INT16U)65535u : (INT16U)ms);
    return 1;
}
