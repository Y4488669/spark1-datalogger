/**
  ******************************************************************************
  * @file    gfx.h
  * @brief   条带画布 + 5×7 位图字体（240×240 屏的极简图形层）
  *
  *          不做整屏帧缓冲：240×240 RGB565 要 115 KB，这颗片没有这么多空闲 RAM。
  *          改成"一次画 16 行"，所有图元都按当前条带裁剪；画完一条就推给屏。
  *
  *          移植自 Zephyr 侧 spark1_datalogger/src/dl_gfx.c（140 行）与
  *          dl_font5x7.h（114 行），只把 display 驱动接口换成 device/display/。
  ******************************************************************************
  */

#ifndef DEVICE_DISPLAY_GFX_H_
#define DEVICE_DISPLAY_GFX_H_

#include <stdint.h>

#include "device/device.h"

#ifdef __cplusplus
extern "C" {
#endif

#define GFX_W 240
#define GFX_H 240

/** 条带高度：16 行 = 7680 字节缓冲 */
#define GFX_STRIP_ROWS  16
#define GFX_STRIP_COUNT (GFX_H / GFX_STRIP_ROWS)

/* RGB565 配色（与 Zephyr 侧一致） */
#define GFX_COLOR_BG     0x0000u
#define GFX_COLOR_FG     0xFFFFu
#define GFX_COLOR_DIM    0x8410u
#define GFX_COLOR_ACCENT 0x07E0u
#define GFX_COLOR_WARN   0xFD20u

#define GFX_TEXT_SCALE_LARGE 2
#define GFX_TEXT_SCALE_SMALL 1

/** 字符格尺寸 */
#define GFX_CHAR_W(scale) (5 * (scale))
#define GFX_CHAR_H(scale) (7 * (scale))

/**
  * @brief 绑定显示设备
  * @param display 已就绪的 display 设备
  */
int Gfx_Init(const struct device *display);

/** @brief 开始画第 y 行起的条带（条带内先全部填背景色） */
void Gfx_Begin(int y);

/** @brief 把当前条带推给屏 */
void Gfx_Flush(void);

/**
  * @brief [y, y+h) 与当前条带是否有交集
  * @note  每页内容要对 16 条条带各调一次绘制函数，绝大多数调用与当前条带
  *        没有交集。先用这个函数挡掉，实测能把整页耗时从 58 ms 降到 21 ms。
  */
int Gfx_Visible(int y, int h);

void Gfx_Px(int x, int y, uint16_t color);
void Gfx_Rect(int x, int y, int w, int h, uint16_t color);
void Gfx_HLine(int x, int y, int w, uint16_t color);
void Gfx_Text(int x, int y, const char *text, int scale, uint16_t color);

/** @brief 同上，但用空格补齐到 chars 列，避免数值长度变化时抖动 */
void Gfx_TextPadded(int x, int y, const char *text, int chars, int scale, uint16_t color);

#ifdef __cplusplus
}
#endif

#endif /* DEVICE_DISPLAY_GFX_H_ */
