/**
  ******************************************************************************
  * @file    datalogger_main.c
  * @brief   datalogger 应用的入口：采样任务 + 三页界面
  *
  *          与主固件（LED 演示）共用板级、设备与内核配置，只是应用层不同：
  *            spark1_datalogger（本文件，主固件）：三传感器采样 + 四页界面 + 日志
  *            led_demo（tests/led_demo/）      ：LED 效果 + 按键演示（UOS-01~04 的验收入口）
  *
  *          启动顺序与主固件一致，具体谁在第几级注册由 core/init 的排序决定：
  *            Board_Init()                       EARLY → PRE_KERNEL_2
  *            OSInit()
  *            sys_init_run_level(POST_KERNEL)    互斥量、消息队列、各任务
  *            sys_init_run_level(APPLICATION)    依赖前面所有成果的条目
  *            OSStart()
  ******************************************************************************
  */

#include "includes.h"

#include "core/init.h"

#include "app/log_store.h"
#include "app/proto.h"

#include "board/devices.h"
#include "device/flash/w25q.h"

int main(void)
{
    Board_Init();               /* 板级与设备：EARLY 到 PRE_KERNEL_2 */

    OSInit();                   /* uC/OS-II 初始化 */

    /* POST_KERNEL：Sampler_Init（队列/互斥量/采样任务）、Ui_Init（界面/按键任务） */
    (void)sys_init_run_level(INIT_LEVEL_POST_KERNEL);

    (void)sys_init_run_level(INIT_LEVEL_APPLICATION);

    /* 采集卡默认关闭：主固件与调试都靠串口看日志，乱发帧会淹掉它们。
     * datalogger 固件打开它，PC 端用 tools/dl_acquire.py 接收。 */
    Proto_SetEnabled(1);

    /* 板载 W25Q64 上的掉电安全日志：启动扫描（只读块头，约 60 ms）
     * 找到上次写到哪，之后每帧同时落盘 */
    {
        static const struct log_store_cfg log_cfg = {
            .base_addr   = 0x000000u,
            .block_count = W25Q_SECTOR_COUNT,
        };

        if (device_is_ready(&dev_w25q) && (Log_Init(&log_cfg) == 0)) {
            Proto_SetLogging(1);
        }
    }

    OSStart();                  /* 启动多任务调度，永不返回 */

    return 0;
}
