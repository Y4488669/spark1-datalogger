/**
  ******************************************************************************
  * @file    ui.h
  * @brief   三页界面 + 四键操作（datalogger 应用）
  *
  *          页面（条带画布逐页重绘，不做整屏缓冲）：
  *            第 0 页 环境：AHT21 温湿度、AP3216C 光照/接近
  *            第 1 页 振动：ICM-20608 三轴加速度、合加速度、角速度、模温
  *            第 2 页 状态：三个采样任务的速率、周期抖动、丢样、运行时间
  *
  *          按键：
  *            KEY0 (LEFT)  上一页
  *            KEY1 (DOWN)  降低刷新率（30 / 10 / 2 Hz 循环）
  *            KEY2 (RIGHT) 下一页
  *            WK_UP (UP)   背光开关
  *
  *          任务间状态只有一个 32 位字（见 ui.c 的说明），不用互斥量。
  ******************************************************************************
  */

#ifndef APP_UI_H_
#define APP_UI_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 创建界面任务与按键任务（POST_KERNEL 级注册） */
int Ui_Init(void);

/* ---------------------------------------------- 供 tools/verify-ui.sh 读 */
extern volatile uint32_t g_ui_full_redraws;  /* 整屏重画次数（换页/换档都算） */
extern volatile uint32_t g_ui_loops;        /* 界面任务循环次数（排障用：卡在绘制还是延时） */
extern volatile uint32_t g_ui_pages;        /* 已绘制页数 */
extern volatile uint32_t g_ui_page;         /* 当前页号 0..2 */
extern volatile uint32_t g_ui_refresh_hz;   /* 当前刷新率 */
extern volatile uint32_t g_ui_frame_us;     /* 最近一页的总耗时 */
extern volatile uint32_t g_ui_draw_us;      /* 其中图元绘制（进条带缓冲） */
extern volatile uint32_t g_ui_flush_us;     /* 其中推送条带到屏（FSMC 写） */
extern volatile uint32_t g_ui_clear_us;     /* 启动时整屏填充一次，单独量 FSMC 吞吐 */
extern volatile uint32_t g_ui_key_events;   /* 收到的按键事件数 */
extern volatile int32_t  g_ui_err;          /* 绘制失败次数 */
extern volatile int32_t  g_ui_selftest_ok;   /* 状态机自检结果（1 = 通过） */
extern volatile uint32_t g_ui_selftest_steps;/* 自检走过的按键事件数 */
extern volatile int32_t  g_ui_cfg_loaded;    /* 启动时是否从 Flash 读到了配置（1 = 是） */
extern volatile uint32_t g_ui_cfg_saves;     /* 保存配置的次数 */
extern volatile int32_t  g_ui_cfg_status;    /* 最近一次保存的返回码 */

/* 按键排障：记录每次事件时的原始引脚字节（bit0..3 = KEY0,KEY1,KEY2,UP，1 = 按下）。
 * 怀疑"按 DOWN 却出现别的动作"时，看这里能分清是硬件位序、消抖还是映射的问题。 */
extern volatile uint32_t g_ui_key_log[16];   /* (事件 << 8) | 原始字节 */
extern volatile uint32_t g_ui_key_log_idx;
extern volatile uint32_t g_ui_rate_changes;   /* 刷新率档位变化次数（排障） */
extern volatile uint32_t g_ui_cfg_page;       /* Flash 里记的页号（0xFFFFFFFF = 无配置） */
extern volatile int32_t  g_ui_cfg_rate;       /* Flash 里记的刷新率档（-1 = 无配置） */
extern volatile uint32_t g_ui_key_raw_last;
extern volatile uint32_t g_ui_boot_csr;      /* 启动时的 RCC_CSR（复位原因） */

#ifdef __cplusplus
}
#endif

#endif /* APP_UI_H_ */
