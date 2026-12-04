/**
  ******************************************************************************
  * @file    lcd.h
  * @brief   星火一号板载 ST7789V3 240×240 屏的**板级**部分
  *
  *          这里只做三件事：把引脚配成 FSMC 复用、把 FSMC 的 NE3 配成 8 位 8080
  *          时序、给屏做硬复位并打开背光。写命令/写像素由 device/display/ 负责。
  *
  *          接线（与 Zephyr 侧板级 DTS 一致，全部 AF12）：
  *            NE3  PG10   片选（FSMC 的 NOR/SRAM bank3 → 0x68000000）
  *            A18  PD13    RS / D/CX：0 = 命令，1 = 数据 → 数据窗 = 基址 + 0x40000
  *            D0   PD14   D1 PD15   D2 PD0   D3 PD1
  *            D4   PE7    D5 PE8    D6 PE9   D7 PE10
  *            NOE  PD4   读选通
  *            NWE  PD5   写选通
  *            RST  PD3   低有效复位
  *            BL   PF9   高有效背光
  *
  *          为什么是 8 位：这块板子只接了 D0-D7。16 位色（RGB565）在 8 位总线上
  *          每个像素要写两次，先高字节后低字节。
  ******************************************************************************
  */

#ifndef BOARD_LCD_H_
#define BOARD_LCD_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** 命令窗（RS=0）：写命令字节 */
#define LCD_CMD_ADDR    (0x68000000UL)
/** 数据窗（RS=1）：写数据/参数、读回数据 */
#define LCD_DATA_ADDR   (0x68000000UL + 0x40000UL)

/** 屏参数（ST7789V3，240×240，无偏移） */
#define LCD_WIDTH       240u
#define LCD_HEIGHT      240u

/** @brief 配置引脚与 FSMC 并复位、开背光（SYS_INIT 在 PRE_KERNEL_1 级注册） */
int Lcd_Bus_Init(void);

/** @brief 拉低复位脚 >10 µs 再放开（屏的初始化序列之前调用） */
void Lcd_Hw_Reset(void);

/** @brief 背光开关 */
void Lcd_Backlight(int on);

/**
  * @brief TE（撕裂同步）脚：PD6，屏每刷完一帧会给一个脉冲
  * @note  这是**不需要眼睛也不需要读总线**的"屏在跑"证据：数一秒内的脉冲数，
  *        正常应接近面板的帧率（60 Hz）。接成上拉输入，屏的 TE 是推挽输出。
  */
void Lcd_TePin_Init(void);

/** @brief 读 TE 脚电平（1 = 高） */
int Lcd_TePin_Read(void);

#ifdef __cplusplus
}
#endif

#endif /* BOARD_LCD_H_ */
