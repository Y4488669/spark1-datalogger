/**
  ******************************************************************************
  * @file    key.h
  * @brief   星火一号板载按键驱动（KEY0/KEY1/KEY2/WK_UP）
  *
  *          硬件连接（见《星火1号开发板原理图 V1.0》sheet 5/6）：
  *            KEY0 (LEFT)  -> PC0   SW3
  *            KEY1 (DOWN)  -> PC1   SW4
  *            KEY2 (RIGHT) -> PC4   SW5
  *            WK_UP (UP)   -> PC5
  *          四个按键一端接 GND，另一端接 MCU 引脚并带 10K 上拉到 +3V3，
  *          所以 **按下为低电平，松开为高电平**（低电平有效）。
  *          为了不依赖外部上拉是否焊了，这里同时打开内部上拉。
  ******************************************************************************
  */

#ifndef BOARD_KEY_H_
#define BOARD_KEY_H_

#include "stm32f4xx_hal.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 引脚定义 */
#define KEY_PORT        GPIOC
#define KEY0_PIN        GPIO_PIN_0      /* KEY0 / LEFT  : 切换 LED 模式 */
#define KEY1_PIN        GPIO_PIN_1      /* KEY1 / DOWN  : 加快（延时变短） */
#define KEY2_PIN        GPIO_PIN_4      /* KEY2 / RIGHT : 变慢（延时变长） */
#define KEY_UP_PIN      GPIO_PIN_5      /* WK_UP / UP   : 暂停 / 继续 */
#define KEY_ALL_PINS    (KEY0_PIN | KEY1_PIN | KEY2_PIN | KEY_UP_PIN)

/* 扫描周期与消抖次数：
 * 任务每 KEY_SCAN_PERIOD_MS 调用一次 KEY_Scan()，
 * 电平连续 KEY_DEBOUNCE_COUNT 次一致才认为稳定（默认 10ms x 2 = 20ms 消抖） */
#define KEY_SCAN_PERIOD_MS   10
#define KEY_DEBOUNCE_COUNT   2

/* 按键事件（只在"按下沿"产生一次；数值必须连续，驱动内部用 KEY_EVENT_KEY0 + i 换算） */
typedef enum
{
    KEY_EVENT_NONE = 0,
    KEY_EVENT_KEY0 = 1,     /* LEFT  */
    KEY_EVENT_KEY1 = 2,     /* DOWN  */
    KEY_EVENT_KEY2 = 3,     /* RIGHT */
    KEY_EVENT_UP   = 4      /* WK_UP */
} key_event_t;

void        KEY_GPIO_Config(void);
uint8_t     KEY_ReadRaw(void);          /* bit0..3 = KEY0,KEY1,KEY2,UP，1 = 按下 */
key_event_t KEY_Scan(void);             /* 每 KEY_SCAN_PERIOD_MS 调一次，返回按下事件 */

#ifdef __cplusplus
}
#endif

#endif /* BOARD_KEY_H_ */
