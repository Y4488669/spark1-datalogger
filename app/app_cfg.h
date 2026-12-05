/**
  ******************************************************************************
  * @file    app_cfg.h
  * @brief   应用配置：任务优先级、栈大小、控制参数
  *
  *          优先级数字越小越高。本工程占用：
  *            1, 5   互斥量的 PIP（见下方说明，不能与任务优先级重复）
  *            2 ~ 4  采样任务（200 Hz / 10 Hz / 1 Hz）
  *            6, 7   LED 与按键任务
  *            8      样本输出任务（最低的用户任务，慢慢发串口）
  *            62     统计任务（OS_TASK_STAT_EN）
  *            63     空闲任务（OS_LOWEST_PRIO）
  ******************************************************************************
  */

#ifndef __APP_CFG_H__
#define __APP_CFG_H__

/******************* 设置任务优先级 *******************/

/* 采样任务优先级最高：5 ms 的周期不能被 LED 或按键任务拖住 */
/* 采集卡开机即启动：PC 端随时可以接 tools/dl_acquire.py。
 * 调试串口日志时想安静，把它改成 0（或运行时 Proto_SetEnabled(0)）。 */
#define PROTO_ENABLE_AT_BOOT    1

#define SAMPLE_FAST_TASK_PRIO   2       /* 200 Hz：ICM-20608 */
#define SAMPLE_MED_TASK_PRIO    3       /*  10 Hz：AP3216C */
#define SAMPLE_SLOW_TASK_PRIO   4       /*   1 Hz：AHT21 */

#define LED_TASK_PRIO           6
#define KEY_TASK_PRIO           7

/* 样本输出任务最低：它会被串口发送阻塞，绝不能挡住采样 */
/* datalogger 应用的界面任务：比采样低、比按键高 */
#define UI_TASK_PRIO            5

#define SAMPLE_OUT_TASK_PRIO    8

/* 日志落盘任务：所有任务里最低。它会在写块时阻塞约 86 ms（擦除 54 ms + 页写），
 * 必须排在采样与输出之后，否则又会把队列拖满。 */
#define LOG_TASK_PRIO           9

/* 互斥量的 PIP（Priority Inheritance Priority）。
 *
 * ！！！！ uC/OS-II 的硬性规则 ！！！！
 * PIP 必须 **比所有会用到这个互斥量的任务优先级都高**（数值更小），
 * 否则 OSMutexPend() 里 `if (OSTCBCur->OSTCBPrio <= pip)` 成立，
 * 会在“已经把锁给出去”的情况下返回 OS_ERR_PIP_LOWER，
 * 调用者若只看 err == OS_ERR_NONE 就不会 Post，锁永久泄漏 -> 死锁。
 * 同时 PIP 也不能和任何任务的优先级重复（OSMutexCreate 会占用 OSTCBPrioTbl[PIP]）。
 *
 * 本工程：控制块的互斥量被 LED(6) 与按键(7) 任务使用，PIP 取 5
 * （比 6 高，且 1..8 里只有 5 没有被任何任务占用）。 */
#define CTRL_MUTEX_PRIO         5

/* I²C2 上的互斥量：ICM-20608(2) 与 AP3216C(3) 两个采样任务共用这条总线。
 * PIP 必须比 2 更小，所以取 1（不与任何任务优先级重复）。 */
#define I2C_MUTEX_PRIO          1

/************ 设置栈大小（单位为 OS_STK，即 4 字节）************/
#define LED_TASK_STK_SIZE       96
#define KEY_TASK_STK_SIZE       96
/* 采样任务的栈要放得下 sensor_value 数组与 Log_Printf 的 128 字节行缓冲，
 * 但采样路径里不打印，所以比输出任务小 */
#define SAMPLE_TASK_STK_SIZE    192
/* 输出任务要调 Log_Printf（128 字节行缓冲）与块导出（512 字节切片），
 * 栈给小了会压穿——实测过一次，表现为串口状态机错乱、导出收不到字节。 */
#define SAMPLE_OUT_TASK_STK_SIZE 384
#define LOG_TASK_STK_SIZE       256

/******************* 采样周期（微秒）*******************/
/* 与 Zephyr 侧一致：ICM 200 Hz、AP3216C 10 Hz、AHT21 1 Hz */
#define SAMPLE_FAST_PERIOD_US   5000u
#define SAMPLE_MED_PERIOD_US    100000u
#define SAMPLE_SLOW_PERIOD_US   1000000u

/* OSQ 深度：200 Hz 下 32 条 = 160 ms 的缓冲，输出任务 2 Hz 聚合一次够用 */
#define SAMPLE_QUEUE_DEPTH      32u

/******************* 默认控制参数 *******************/
#define CTRL_DELAY_MIN_MS       100     /* 最快：每步 100ms */
#define CTRL_DELAY_MAX_MS       1000    /* 最慢：每步 1000ms */
#define CTRL_DELAY_STEP_MS      100     /* 每次按键调整 100ms */
#define CTRL_DELAY_DEFAULT_MS   500     /* 上电默认 500ms */

#endif /* __APP_CFG_H__ */
