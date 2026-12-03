/**
  ******************************************************************************
  * @file    app_cfg.h
  * @brief   应用配置：任务优先级、栈大小、控制参数
  *
  *          优先级数字越小越高。本工程占用：
  *            2 ~ 4  用户任务
  *            6      互斥量
  *            62     统计任务（OS_TASK_STAT_EN）
  *            63     空闲任务（OS_LOWEST_PRIO）
  ******************************************************************************
  */

#ifndef __APP_CFG_H__
#define __APP_CFG_H__

/******************* 设置任务优先级 *******************/
#define LED_TASK_PRIO           4
#define KEY_TASK_PRIO           5

/* 互斥量的 PIP（Priority Inheritance Priority）。
 *
 * ！！！！ uC/OS-II 的硬性规则 ！！！！
 * PIP 必须 **比所有会用到这个互斥量的任务优先级都高**（数值更小），
 * 否则 OSMutexPend() 里 `if (OSTCBCur->OSTCBPrio <= pip)` 成立，
 * 会在“已经把锁给出去”的情况下返回 OS_ERR_PIP_LOWER，
 * 调用者若只看 err == OS_ERR_NONE 就不会 Post，锁永久泄漏 -> 死锁。
 * 同时 PIP 也不能和任何任务的优先级重复（OSMutexCreate 会占用 OSTCBPrioTbl[PIP]）。
 *
 * 本工程：任务用 4 / 5，所以 PIP 取 3。 */
#define CTRL_MUTEX_PRIO         3

/************ 设置栈大小（单位为 OS_STK，即 4 字节）************/
#define LED_TASK_STK_SIZE       96
#define KEY_TASK_STK_SIZE       96

/******************* 默认控制参数 *******************/
#define CTRL_DELAY_MIN_MS       100     /* 最快：每步 100ms */
#define CTRL_DELAY_MAX_MS       1000    /* 最慢：每步 1000ms */
#define CTRL_DELAY_STEP_MS      100     /* 每次按键调整 100ms */
#define CTRL_DELAY_DEFAULT_MS   500     /* 上电默认 500ms */

#endif /* __APP_CFG_H__ */
