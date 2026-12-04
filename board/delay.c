/**
  ******************************************************************************
  * @file    delay.c
  * @brief   毫秒级延时：跑着内核就让出 CPU，没跑就忙等
  *
  *          两个后端：
  *            - 裸机自检固件（bus_scan、sensor_read）：没有 uC/OS-II，用 HAL_Delay；
  *            - 主固件：调度器跑起来后由 app/os_glue.c 提供强符号 Delay_Ms_Os()，
  *              用 OSTimeDly 让出 CPU，低优先级任务与空闲任务不会被堵住。
  *
  *          用弱符号而不是 #ifdef：驱动（device/）不该知道内核在不在，
  *          两个固件也就不用各自定义一份编译开关。
  ******************************************************************************
  */

#include "stm32f4xx_hal.h"

#include "board/delay.h"

/**
  * @brief 内核版的延时后端（弱符号，默认"我处理不了"）
  * @return 1 已经延时完；0 未处理，由 Delay_Ms() 退回忙等
  */
__attribute__((weak)) int Delay_Ms_Os(uint32_t ms)
{
    (void)ms;
    return 0;
}

void Delay_Ms(uint32_t ms)
{
    if (Delay_Ms_Os(ms) != 0) {
        return;
    }
    HAL_Delay(ms);
}
