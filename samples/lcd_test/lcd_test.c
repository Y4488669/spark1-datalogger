/**
  ******************************************************************************
  * @file    lcd_test.c
  * @brief   显示屏自检固件：填色、读回比对、测帧时间
  *
  *          这块板子的 NOE 接到了 FSMC，所以能读回 GRAM——
  *          "画上去"和"真的显示出来"可以用读回值证明，不必靠人眼看。
  *
  *          自检流程：
  *            1. 读 RDDID（0x04）确认屏在总线上
  *            2. 在 (10,10) 画 8×8 的已知图案，读回 GRAM 逐点比对
  *            3. 全屏填色并计时（DWT），得到帧时间
  *            4. 循环刷不同颜色，方便肉眼确认
  *
  *          结果全部写进 RAM 全局，由 tools/verify-lcd.sh 读取。
  ******************************************************************************
  */

#include <stdint.h>

#include "stm32f4xx_hal.h"

#include "board/board.h"
#include "board/delay.h"
#include "board/devices.h"
#include "board/dwt.h"
#include "board/lcd.h"          /* LCD_CMD_ADDR / LCD_DATA_ADDR：原始字节转储用 */
#include "board/uart.h"

#include "device/device.h"
#include "device/display/display.h"
#include "device/display/gfx.h"
#include "device/display/st7789v.h"

#define PROBE_X 10u
#define PROBE_Y 10u
#define PROBE_W 8u
#define PROBE_H 8u

/* ------------------------------------------------ 供 tools/verify-lcd.sh 读 */
volatile int32_t  g_lcd_ready;              /* device_is_ready() */
volatile int32_t  g_lcd_id_ok;              /* RDDID 读回看起来有效 */
volatile int32_t  g_lcd_id_raw;             /* 三字节 ID 拼成一个字，供排障 */
volatile int32_t  g_lcd_readback_ok;        /* 1 = 写进去的像素原样读回来 */
volatile uint32_t g_lcd_readback_bad;       /* 不一致的像素个数 */
volatile int32_t  g_lcd_readback_first;     /* 第一个读回的像素（排障用） */
volatile uint32_t g_lcd_frame_us;           /* 一次全屏填色的耗时 */
volatile uint32_t g_lcd_frames;             /* 已刷帧数 */
volatile uint32_t g_lcd_err;                /* 驱动返回错误的次数 */
volatile uint32_t g_gfx_page_us;            /* 用 gfx 画满一整屏（16 条）的耗时 */
volatile uint32_t g_gfx_pages;              /* 已画页数 */

/* TE 计数：不需要读总线也不需要人眼，"屏在刷新"的硬证据 */
volatile uint32_t g_lcd_te_edges;           /* 观测窗口内的上升沿数 */
volatile uint32_t g_lcd_te_window_ms;       /* 观测窗口长度 */
volatile int32_t  g_lcd_te_level;           /* 采样时刻的电平（排障） */

/* 原始字节转储：读通路出问题时靠它看清"命令之后到底回来了什么" */
volatile uint8_t  g_lcd_raw_id[8];
volatile uint8_t  g_lcd_raw_ram[16];

static uint16_t s_probe_src[PROBE_W * PROBE_H];
static uint16_t s_probe_rd[PROBE_W * PROBE_H];

/* SysTick 已在板级初始化里配好，这里只喂 HAL 的毫秒计数器 */
void SysTick_Handler(void)
{
    HAL_IncTick();
}

static void probe_pattern(void)
{
    for (uint32_t i = 0; i < (PROBE_W * PROBE_H); i++) {
        /* 每个像素都不同，避免"读回全是同一个值"也能通过 */
        s_probe_src[i] = (uint16_t)(0x1234u + (uint16_t)(i * 0x0101u));
    }
}

/** @brief 直接把总线上的原始字节读出来（绕过驱动的空转字节处理） */
static void raw_dump(void)
{
    volatile uint8_t *cmd  = (volatile uint8_t *)LCD_CMD_ADDR;
    volatile uint8_t *data = (volatile uint8_t *)LCD_DATA_ADDR;

    cmd[0] = 0x04u;                     /* RDDID */
    for (uint32_t i = 0; i < sizeof(g_lcd_raw_id); i++) {
        g_lcd_raw_id[i] = data[0];
    }

    /* 设一个 1×1 窗口再读 GRAM，看 0x2E 之后先回来几个空转字节 */
    cmd[0] = 0x2Au;
    data[0] = 0x00u; data[0] = 0x0Au; data[0] = 0x00u; data[0] = 0x0Au;
    cmd[0] = 0x2Bu;
    data[0] = 0x00u; data[0] = 0x0Au; data[0] = 0x00u; data[0] = 0x0Au;
    cmd[0] = 0x2Eu;                     /* RAMRD */
    for (uint32_t i = 0; i < sizeof(g_lcd_raw_ram); i++) {
        g_lcd_raw_ram[i] = data[0];
    }
}

/**
  * @brief 数 TE 脚的上升沿
  * @note  TE 只在 V-blanking 期间为高；60 Hz 下 1 秒约 60 个脉冲。
  *        轮询用 DWT 控制窗口长度，不依赖 SysTick 精度。
  */
static void te_test(const struct device *dev, uint32_t window_ms)
{
    uint32_t t0 = DWT_NowCycles();
    uint32_t window_cyc = window_ms * 1000u * DWT_CyclesPerUs();
    int prev = Lcd_TePin_Read();

    g_lcd_te_edges = 0u;
    while ((DWT_NowCycles() - t0) < window_cyc) {
        int now = Lcd_TePin_Read();

        if ((prev == 0) && (now != 0)) {
            g_lcd_te_edges++;
        }
        prev = now;
    }
    g_lcd_te_window_ms = window_ms;
    g_lcd_te_level = Lcd_TePin_Read();
    (void)dev;
}

static void readback_test(const struct device *dev)
{
    probe_pattern();

    if (display_write(dev, PROBE_X, PROBE_Y, PROBE_W, PROBE_H, s_probe_src) != 0) {
        g_lcd_err++;
        return;
    }

    if (st7789v_read_ram(dev, PROBE_X, PROBE_Y, PROBE_W, PROBE_H, s_probe_rd) != 0) {
        g_lcd_err++;
        return;
    }

    g_lcd_readback_first = (int32_t)s_probe_rd[0];
    g_lcd_readback_bad = 0u;
    for (uint32_t i = 0; i < (PROBE_W * PROBE_H); i++) {
        if (s_probe_rd[i] != s_probe_src[i]) {
            g_lcd_readback_bad++;
        }
    }
    g_lcd_readback_ok = (g_lcd_readback_bad == 0u) ? 1 : 0;
}

/** @brief 把非负整数写成十进制（不用 snprintf：会把 newlib 的 printf 拉进来） */
static void uint_to_str(uint32_t v, char *out)
{
    char tmp[12];
    int n = 0;

    do {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while ((v != 0u) && (n < (int)sizeof(tmp)));

    for (int i = 0; i < n; i++) {
        out[i] = tmp[n - 1 - i];
    }
    out[n] = '\0';
}

/** @brief 用条带画布画一整页：标题 + 两条色带 + 一串文字 */
static void draw_page(int page)
{
    uint32_t t0 = DWT_NowCycles();
    char line[24];

    for (int strip = 0; strip < GFX_STRIP_COUNT; strip++) {
        int y = strip * GFX_STRIP_ROWS;

        Gfx_Begin(y);
        Gfx_Rect(0, y, GFX_W, GFX_STRIP_ROWS, GFX_COLOR_BG);
        Gfx_Rect(0, 0, GFX_W, 20, GFX_COLOR_ACCENT);            /* 顶部色带 */
        Gfx_Rect(0, GFX_H - 16, GFX_W, 16, GFX_COLOR_DIM);      /* 底部色带 */

        Gfx_Text(4, 6, "spark1 lcd", GFX_TEXT_SCALE_SMALL, GFX_COLOR_BG);
        Gfx_Text(4, 40, "ST7789V3 8080", GFX_TEXT_SCALE_LARGE, GFX_COLOR_FG);
        Gfx_Text(4, 60, "240x240 RGB565", GFX_TEXT_SCALE_SMALL, GFX_COLOR_FG);

        line[0] = 'p'; line[1] = 'a'; line[2] = 'g'; line[3] = 'e'; line[4] = ' ';
        uint_to_str((uint32_t)page, &line[5]);
        Gfx_Text(4, 80, line, GFX_TEXT_SCALE_LARGE, GFX_COLOR_WARN);

        Gfx_Text(4, GFX_H - 12, "gfx strip canvas", GFX_TEXT_SCALE_SMALL, GFX_COLOR_FG);
        Gfx_Flush();
    }

    g_gfx_page_us = (DWT_NowCycles() - t0) / DWT_CyclesPerUs();
    g_gfx_pages++;
}

int main(void)
{
    const struct device *dev = &dev_lcd;
    uint32_t phase = 0u;

    Board_Init();

    g_lcd_ready = device_is_ready(dev) ? 1 : 0;
    if (g_lcd_ready == 0) {
        Log_Printf("lcd: 设备未就绪\n");
        for (;;) {
        }
    }

    g_lcd_id_ok  = ((const struct st7789v_data *)dev->data)->id_ok;
    g_lcd_id_raw = ((int32_t)((const struct st7789v_data *)dev->data)->id[0] << 16) |
                   ((int32_t)((const struct st7789v_data *)dev->data)->id[1] << 8) |
                   ((int32_t)((const struct st7789v_data *)dev->data)->id[2]);

    Lcd_TePin_Init();
    (void)st7789v_te_enable(dev);
    te_test(dev, 1000u);

    raw_dump();
    readback_test(dev);

    Log_Printf("lcd: ready=%ld id_ok=%ld id=0x%06lx te=%lu/%lums readback_ok=%ld bad=%lu\n",
               (long)g_lcd_ready, (long)g_lcd_id_ok, (long)g_lcd_id_raw,
               (unsigned long)g_lcd_te_edges, (unsigned long)g_lcd_te_window_ms,
               (long)g_lcd_readback_ok, (unsigned long)g_lcd_readback_bad);

    for (;;) {
        static const uint16_t colors[] = {
            DISPLAY_RED, DISPLAY_GREEN, DISPLAY_BLUE, DISPLAY_WHITE,
            DISPLAY_YELLOW, DISPLAY_CYAN, DISPLAY_GRAY, DISPLAY_BLACK,
        };
        uint32_t t0 = DWT_NowCycles();

        if (display_clear(dev, colors[phase % (sizeof(colors) / sizeof(colors[0]))]) != 0) {
            g_lcd_err++;
        } else {
            g_lcd_frame_us = (DWT_NowCycles() - t0) / DWT_CyclesPerUs();
            g_lcd_frames++;
        }

        /* 第 2 帧之后不再测（避免和刷屏抢时间），只在串口打一次 */
        if (g_lcd_frames == 2u) {
            Log_Printf("lcd: frame=%lu us (%lu fps)\n",
                       (unsigned long)g_lcd_frame_us,
                       (unsigned long)(1000000u / (g_lcd_frame_us ? g_lcd_frame_us : 1u)));
        }

        /* 每 4 次填色画一页 gfx 内容，两套都验一遍 */
        if ((phase % 4u) == 3u) {
            if (Gfx_Init(dev) == 0) {
                draw_page((int)phase);
            }
        }

        phase++;
        Delay_Ms(500u);
    }
}
