/**
  ******************************************************************************
  * @file    gfx.c
  * @brief   条带画布 + 5×7 字体（移植自 Zephyr 侧 dl_gfx.c）
  *
  *          为什么用条带而不是帧缓冲：240×240 RGB565 = 115200 字节，
  *          本工程 RAM 只有 128 KB 且已经被 uC/OS-II 与任务栈占掉大半。
  *          条带一次 16 行 = 7680 字节，翻页时逐条推送。
  *
  *          每个图元都要按"当前条带"裁剪：图元可能跨越条带边界，
  *          调用者负责对每一段调用 Gfx_Begin(y) → 画 → Gfx_Flush()。
  ******************************************************************************
  */

#include <string.h>

#include "device/display/gfx.h"
#include "device/display/display.h"
#include "device/display/font5x7.h"

static const struct device *s_display;

/* 条带缓冲：**按线上字节序**存（每像素 hi 在前）。
 * 这样推屏就是一次纯字节拷贝，能跑到 FSMC 物理上限。
 * 若存成 uint16，推屏每像素要多一次移位，实测慢 3~4 倍（整屏 54 ms vs 13.4 ms）。 */
static uint8_t s_strip[GFX_W * GFX_STRIP_ROWS * 2u];
static int     s_strip_y;

int Gfx_Init(const struct device *display)
{
    if ((display == NULL) || (display->api == NULL)) {
        return -1;
    }
    s_display = display;
    return 0;
}

void Gfx_Begin(int y)
{
    s_strip_y = y;
    memset(s_strip, 0, sizeof(s_strip));
}

void Gfx_Flush(void)
{
    if (s_display == NULL) {
        return;
    }
    (void)display_write_be(s_display, 0u, (uint16_t)s_strip_y, GFX_W, GFX_STRIP_ROWS,
                           s_strip);
}

int Gfx_Visible(int y, int h)
{
    return ((y + h) > s_strip_y) && (y < (s_strip_y + GFX_STRIP_ROWS));
}

void Gfx_Px(int x, int y, uint16_t color)
{
    const int row = y - s_strip_y;
    uint32_t off;

    if ((x < 0) || (x >= GFX_W) || (row < 0) || (row >= GFX_STRIP_ROWS)) {
        return;
    }
    off = (uint32_t)((row * GFX_W) + x) * 2u;
    s_strip[off] = (uint8_t)(color >> 8);
    s_strip[off + 1u] = (uint8_t)(color & 0xFFu);
}

void Gfx_Rect(int x, int y, int w, int h, uint16_t color)
{
    int row0 = y - s_strip_y;
    int row1 = row0 + h;
    int x0;
    int x1;

    if ((w <= 0) || (h <= 0) || (row1 <= 0) || (row0 >= GFX_STRIP_ROWS)) {
        return;
    }

    x0 = (x < 0) ? 0 : x;
    x1 = (x + w > GFX_W) ? GFX_W : (x + w);
    if (x0 >= x1) {
        return;
    }

    row0 = (row0 < 0) ? 0 : row0;
    row1 = (row1 > GFX_STRIP_ROWS) ? GFX_STRIP_ROWS : row1;

    for (int row = row0; row < row1; row++) {
        uint8_t *p = &s_strip[((uint32_t)(row * GFX_W) + (uint32_t)x0) * 2u];

        for (int col = x0; col < x1; col++) {
            p[0] = (uint8_t)(color >> 8);
            p[1] = (uint8_t)(color & 0xFFu);
            p += 2;
        }
    }
}

void Gfx_HLine(int x, int y, int w, uint16_t color)
{
    Gfx_Rect(x, y, w, 1, color);
}

void Gfx_Text(int x, int y, const char *text, int scale, uint16_t color)
{
    if ((text == NULL) || (scale <= 0)) {
        return;
    }

    for (int i = 0; text[i] != '\0'; i++) {
        unsigned char ch = (unsigned char)text[i];
        const uint8_t *glyph;
        int gx;

        if ((ch < GFX_FONT_FIRST) || (ch > GFX_FONT_LAST)) {
            ch = (unsigned char)'?';
        }
        glyph = gfx_font[ch - GFX_FONT_FIRST];
        gx = x + (i * GFX_FONT_W * scale);

        for (int col = 0; col < GFX_FONT_W; col++) {
            const uint8_t bits = glyph[col];

            for (int row = 0; row < GFX_FONT_H; row++) {
                if (((bits >> row) & 1u) != 0u) {
                    Gfx_Rect(gx + (col * scale), y + (row * scale), scale, scale, color);
                }
            }
        }
    }
}

void Gfx_TextPadded(int x, int y, const char *text, int chars, int scale, uint16_t color)
{
    char padded[32];
    size_t len;

    if ((text == NULL) || (chars <= 0) || (chars >= (int)sizeof(padded))) {
        return;
    }

    memset(padded, ' ', sizeof(padded));
    len = strlen(text);
    if (len > (size_t)chars) {
        len = (size_t)chars;
    }
    memcpy(padded, text, len);
    padded[chars] = '\0';

    Gfx_Text(x, y, padded, scale, color);
}
