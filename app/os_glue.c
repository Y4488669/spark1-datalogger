/**
  ******************************************************************************
  * @file    os_glue.c
  * @brief   内核相关的胶水：让 Delay_Ms() 在任务里让出 CPU
  *
  *          board/delay.c 里的 Delay_Ms_Os() 是弱符号（默认返回"没处理"，
  *          于是退回 HAL_Delay 忙等）。主固件在这里给出强符号：
  *          调度器跑起来之后用 OSTimeDly，调度器没跑（启动阶段）仍然忙等。
  *
  *          为什么必须区分：启动阶段（Board_Init()、设备初始化）调用 OSTimeDly
  *          会因为调度器未启动而挂死或返回 OS_ERR_*；任务态里忙等则会把
  *          低优先级任务和空闲任务一起堵住（AHT21 转换要等 90 ms）。
  ******************************************************************************
  */

#include "includes.h"

#include "board/delay.h"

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
