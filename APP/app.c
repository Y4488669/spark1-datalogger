/**
  ******************************************************************************
  * @file    app.c
  * @brief   用户任务：板载 RGB LED 闪烁
  *
  *          星火一号的 RGB LED 是共阳接法（低电平点亮），只有红/蓝两个脚被引出：
  *            LED1 -> PF12 红色
  *            LED2 -> PF11 蓝色
  *            LED3 -> 红蓝同时（看起来偏紫）
  ******************************************************************************
  */

#include "includes.h"

void Task_LED(void *p_arg)
{
    (void)p_arg;                /* 'p_arg' 没有用到，防止编译器报未使用参数 */

    /* 打开统计任务（os_cfg.h 中 OS_TASK_STAT_EN = 1），
       用来统计 CPU 使用率 OSCPUUsage；不需要可删掉这两行 */
    OSStatInit();

    while (1)
    {
        LED1(ON);               /* 红灯亮 */
        OSTimeDlyHMSM(0, 0, 0, 500);
        LED1(OFF);

        LED2(ON);               /* 蓝灯亮 */
        OSTimeDlyHMSM(0, 0, 0, 500);
        LED2(OFF);

        LED3(ON);               /* 红蓝同时亮 */
        OSTimeDlyHMSM(0, 0, 0, 500);
        LED3(OFF);

        OSTimeDlyHMSM(0, 0, 0, 500);
    }
}
