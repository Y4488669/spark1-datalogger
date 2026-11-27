/**
  ******************************************************************************
  * @file    includes.h
  * @brief   公共头文件汇总
  ******************************************************************************
  */

#ifndef __INCLUDES_H__
#define __INCLUDES_H__

#include "stm32f4xx_hal.h"

#include "ucos_ii.h"        /* uC/OS-II 系统函数头文件      */
#include "app_cfg.h"        /* 任务优先级 / 栈大小配置      */

#include "bsp.h"            /* 与开发板相关的函数           */
#include "clock.h"          /* 系统时钟配置                 */
#include "app.h"            /* 用户任务函数                 */
#include "led.h"            /* LED 驱动函数                 */
#include "key.h"            /* 按键驱动                     */

#endif /* __INCLUDES_H__ */
