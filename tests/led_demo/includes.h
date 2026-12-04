/**
  ******************************************************************************
  * @file    includes.h
  * @brief   LED 演示固件的公共头文件汇总（主固件不用这个）
  ******************************************************************************
  */

#ifndef LED_DEMO_INCLUDES_H_
#define LED_DEMO_INCLUDES_H_

#include "stm32f4xx_hal.h"

#include "ucos_ii.h"
#include "app/app_cfg.h"

#include "board/board.h"
#include "board/key.h"

#include "app.h"            /* 用户任务函数（本目录下的 app.c） */

#endif /* LED_DEMO_INCLUDES_H_ */
