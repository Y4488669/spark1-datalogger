/**
  ******************************************************************************
  * @file    ui.c
  * @brief   三页界面与按键处理
  *
  *          分工：
  *            Task_Ui  (prio 5)：按刷新率重绘当前页；每页 16 条条带逐条推送
  *            Task_Key (prio 6)：每 10 ms 扫一次按键，把事件翻译成状态字的变化
  *
  *          任务间状态只有**一个 32 位字** s_ui_state（页号、刷新率、背光、脏位
  *          各占几位）。Cortex-M 上对齐的 32 位读写在单条指令里完成，所以
  *          不需要互斥量——也就省掉一个 PIP 优先级（本工程 1..8 已经被
  *          采样任务、LED/按键任务、输出任务和 I²C 互斥量占满）。
  *
  *          数值格式化不用 printf：newlib 的 printf 会把浮点/宽字符实现拉进来
  *          （链接时会报 dangerous relocation），这里手写定点格式化。
  ******************************************************************************
  */

#include "includes.h"

#include "core/init.h"

#include "app/app_cfg.h"
#include "app/fastmath.h"
#include "app/fft.h"
#include "app/sampler.h"
#include "app/ui.h"

#include "board/cfg_store.h"          /* 配置持久化 */
#include "board/devices.h"
#include "board/dwt.h"
#include "board/key.h"
#include "board/lcd.h"

#include "device/device.h"
#include "device/display/display.h"
#include "device/display/gfx.h"

/* ------------------------------------------------------------------ 状态字 */

/* 位布局：页号 [1:0]、刷新率档 [3:2]、背光 [4]、脏位 [5] */
#define UI_PAGE_MASK      0x3u
#define UI_PAGE_COUNT     4u
#define UI_RATE_SHIFT     2
#define UI_RATE_MASK      0x3u
#define UI_BACKLIGHT_BIT  (1u << 4)
#define UI_DIRTY_BIT      (1u << 5)

static volatile uint32_t s_ui_state;

/* 最新的幅度谱：由界面任务按 1 Hz 更新，频谱页只管画。
 * 这样切到频谱页立刻有内容，不用等 5 秒攒样本。 */
static float s_fft_mag[FFT_BINS];

volatile uint32_t g_ui_full_redraws;
volatile uint32_t g_ui_loops;
volatile uint32_t g_ui_pages;
volatile uint32_t g_ui_page;
volatile uint32_t g_ui_refresh_hz;
volatile uint32_t g_ui_frame_us;
volatile uint32_t g_ui_draw_us;
volatile uint32_t g_ui_flush_us;
volatile uint32_t g_ui_clear_us;
volatile uint32_t g_ui_key_events;
volatile int32_t  g_ui_err;
volatile int32_t  g_ui_selftest_ok;
volatile uint32_t g_ui_selftest_steps;
volatile int32_t  g_ui_cfg_loaded;
volatile uint32_t g_ui_cfg_saves;
volatile int32_t  g_ui_cfg_status;
volatile uint32_t g_ui_key_log[16];
volatile uint32_t g_ui_key_log_idx;
volatile uint32_t g_ui_rate_changes;
volatile uint32_t g_ui_cfg_page;      /* 从 Flash 读到的页号（-1 表示没有配置） */
volatile int32_t  g_ui_cfg_rate;
volatile uint32_t g_ui_key_raw_last;
volatile uint32_t g_ui_boot_csr;

static OS_STK s_stk_ui[SAMPLE_TASK_STK_SIZE];       /* 与采样任务同尺寸，够用 */
static OS_STK s_stk_key[SAMPLE_TASK_STK_SIZE];

/* 刷新率档位 */
/* 三档刷新率，档位 0 最快、2 最慢。
 *
 * 注意设定值是"请求的周期"，实测帧率受一页耗时限制：改成只刷动态区间、
 * 并把画布按线上字节序存之后，一页约 20 ms（推屏 16.7 ms + 图元 3.6 ms），
 * 所以 25 Hz 设定实测约 16 帧/秒，10 Hz 约 8 帧/秒。 */
static const uint32_t s_rate_hz[] = { 25u, 10u, 2u };
#define UI_RATE_COUNT (sizeof(s_rate_hz) / sizeof(s_rate_hz[0]))

/* ------------------------------------------------------------------ 小工具 */

/** @brief 把整数写成定点小数：value 单位 1e-(decimals) */
static void fmt_fixed(char *out, int32_t value, int decimals, int width)
{
    char digits[12];
    int n = 0;
    int pos = 0;
    int neg = (value < 0);
    uint32_t mag = (uint32_t)(neg ? -value : value);
    uint32_t div = 1u;
    int i;

    for (i = 0; i < decimals; i++) {
        div *= 10u;
    }

    /* 整数部分 */
    {
        uint32_t ipart = mag / div;
        char tmp[10];
        int m = 0;

        do {
            tmp[m++] = (char)('0' + (ipart % 10u));
            ipart /= 10u;
        } while ((ipart != 0u) && (m < (int)sizeof(tmp)));

        for (i = m - 1; i >= 0; i--) {
            digits[n++] = tmp[i];
        }
    }

    if (decimals > 0) {
        uint32_t frac = mag % div;

        digits[n++] = '.';
        for (i = decimals; i > 0; i--) {
            uint32_t d = frac / (uint32_t)(i == 1 ? 1u : (i == 2 ? 10u : 100u));

            digits[n++] = (char)('0' + (d % 10u));
        }
    }

    if (neg) {
        out[pos++] = '-';
    }
    /* 右对齐到 width 列 */
    for (i = n; i < (width - (neg ? 1 : 0)); i++) {
        out[pos++] = ' ';
    }
    for (i = 0; i < n; i++) {
        out[pos++] = digits[i];
    }
    out[pos] = '\0';
}

/** @brief 带可见性判断的文本绘制（条带没覆盖到就整个跳过） */
static void text_if_visible(int x, int y, const char *text, int scale, uint16_t color)
{
    if (Gfx_Visible(y, GFX_CHAR_H(scale)) == 0) {
        return;
    }
    Gfx_Text(x, y, text, scale, color);
}

/** @brief 在当前条带里画一行 "标签: 值 单位"；值右对齐避免数字跳动 */
static void draw_row(int y, const char *label, const char *value, const char *unit,
                     uint16_t color)
{
    if (Gfx_Visible(y, GFX_CHAR_H(GFX_TEXT_SCALE_LARGE)) == 0) {
        return;
    }
    text_if_visible(4, y, label, GFX_TEXT_SCALE_SMALL, color);
    text_if_visible(92, y, value, GFX_TEXT_SCALE_LARGE, color);
    if (unit != NULL) {
        text_if_visible(180, y + 4, unit, GFX_TEXT_SCALE_SMALL, GFX_COLOR_DIM);
    }
}

/* ------------------------------------------------------------------ 三页内容 */

/** 第 0 页：环境（温湿度 + 光照/接近） */
static void page_env(int y, int row0)
{
    char buf[16];

    text_if_visible(4, row0, "ENVIRONMENT", GFX_TEXT_SCALE_SMALL, GFX_COLOR_ACCENT);

    fmt_fixed(buf, g_samp_aht_temp_mc, 1, 6);       /* 毫摄氏度 → x.x */
    draw_row(row0 + 18, "TEMP C", buf, "", GFX_COLOR_FG);

    /* 湿度存的是百万分之一：除以 10000 得到 0.01 % */
    fmt_fixed(buf, g_samp_aht_hum_mppm / 10000, 2, 6);
    draw_row(row0 + 42, "HUMI %", buf, "", GFX_COLOR_FG);

    fmt_fixed(buf, g_samp_ap_als, 0, 6);
    draw_row(row0 + 66, "LIGHT", buf, "count", GFX_COLOR_WARN);

    fmt_fixed(buf, g_samp_ap_prox, 0, 6);
    draw_row(row0 + 90, "PROX", buf, "count", GFX_COLOR_WARN);

    /* 光照条：把 ALS 计数按 0..4095 映射到 0..200 像素 */
    if (Gfx_Visible(row0 + 112, 6) != 0) {
        int w = (int)(g_samp_ap_als / 20);

        if (w > 200) {
            w = 200;
        }
        if (w > 0) {
            Gfx_Rect(4, row0 + 112, w, 6, GFX_COLOR_ACCENT);
        }
    }
    (void)y;
}

/** 第 1 页：振动（ICM-20608 加速度 + 角速度） */
static void page_vib(int y, int row0)
{
    char buf[16];
    char tri[20];
    int len = 0;
    int32_t ax = g_samp_icm_mg[0];
    int32_t ay = g_samp_icm_mg[1];
    int32_t az = g_samp_icm_mg[2];
    uint32_t sq = (uint32_t)(ax * ax) + (uint32_t)(ay * ay) + (uint32_t)(az * az);
    uint32_t root = 0;
    uint32_t rem = 0;

    text_if_visible(4, row0, "VIBRATION", GFX_TEXT_SCALE_SMALL, GFX_COLOR_ACCENT);

    /* 三轴写在同一个字符串里，省纵向空间 */
    {
        const char axis[3] = { 'x', 'y', 'z' };
        int32_t val[3];

        val[0] = ax; val[1] = ay; val[2] = az;
        for (int i = 0; i < 3; i++) {
            char v[12];

            tri[len++] = axis[i];
            fmt_fixed(v, val[i], 0, 4);
            for (int k = 0; v[k] != '\0' && len < 18; k++) {
                tri[len++] = v[k];
            }
        }
        tri[len] = '\0';
    }
    text_if_visible(4, row0 + 16, tri, GFX_TEXT_SCALE_LARGE, GFX_COLOR_FG);
    text_if_visible(4, row0 + 36, "accel mg", GFX_TEXT_SCALE_SMALL, GFX_COLOR_DIM);

    /* 整数开方：16 次迭代对 32 位输入足够 */
    for (int i = 0; i < 16; i++) {
        root <<= 1;
        rem = (rem << 2) | (sq >> 30);
        sq <<= 2;
        if (root < rem) {
            rem -= root + 1u;
            root += 2u;
        }
    }
    fmt_fixed(buf, (int32_t)(root >> 1), 0, 6);
    draw_row(row0 + 52, "|a| mg", buf, "", GFX_COLOR_ACCENT);

    /* 角速度：0.1 度/秒 → x.x */
    fmt_fixed(buf, g_samp_icm_ddps[0], 1, 6);
    draw_row(row0 + 74, "GX dps", buf, "", GFX_COLOR_FG);
    fmt_fixed(buf, g_samp_icm_ddps[1], 1, 6);
    draw_row(row0 + 94, "GY dps", buf, "", GFX_COLOR_FG);
    fmt_fixed(buf, g_samp_icm_ddps[2], 1, 6);
    draw_row(row0 + 114, "GZ dps", buf, "", GFX_COLOR_FG);
    (void)y;
}

/** 第 2 页：采样状态 */
static void page_stat(int y, int row0)
{
    char buf[16];

    text_if_visible(4, row0, "SAMPLER", GFX_TEXT_SCALE_SMALL, GFX_COLOR_ACCENT);

    fmt_fixed(buf, (int32_t)g_samp_fast_count, 0, 6);
    draw_row(row0 + 16, "FAST", buf, "200Hz", GFX_COLOR_FG);

    fmt_fixed(buf, (int32_t)g_samp_med_count, 0, 6);
    draw_row(row0 + 40, "MED", buf, "10Hz", GFX_COLOR_FG);

    fmt_fixed(buf, (int32_t)g_samp_slow_count, 0, 6);
    draw_row(row0 + 64, "SLOW", buf, "1Hz", GFX_COLOR_FG);

    fmt_fixed(buf, (int32_t)g_samp_period_max_us, 0, 6);
    draw_row(row0 + 88, "PERIOD", buf, "us max", GFX_COLOR_WARN);

    fmt_fixed(buf, (int32_t)g_samp_post_fail, 0, 6);
    draw_row(row0 + 112, "DROP", buf, "", GFX_COLOR_WARN);
    (void)y;
}

/**
  * @brief 第 3 页：加速度频谱（0..100 Hz）
  * @note  FFT 每画一页算一次（约 2 ms）。样本由采样任务以 200 Hz 推进环形缓冲，
  *        攒满 1024 个（5.12 秒）才有谱。生产者在写、这里在读，最坏取到半新
  *        半旧的窗——对频谱展示无影响，不做加锁。
  */
static void page_spectrum(int y, int row0)
{
    const float *mag = s_fft_mag;
    char buf[16];

    if (Fft_Ready() == 0) {
        text_if_visible(4, row0, "SPECTRUM", GFX_TEXT_SCALE_SMALL, GFX_COLOR_ACCENT);
        text_if_visible(4, row0 + 40, "collecting..", GFX_TEXT_SCALE_LARGE, GFX_COLOR_DIM);
        (void)y;
        return;
    }

    text_if_visible(4, row0, "SPECTRUM 0-100Hz", GFX_TEXT_SCALE_SMALL, GFX_COLOR_ACCENT);

    /* 坐标轴与刻度 */
    if (Gfx_Visible(row0 + 14, 150) != 0) {
        Gfx_HLine(4, row0 + 14 + 148, 232, GFX_COLOR_DIM);
        for (int f = 0; f <= 100; f += 25) {
            const int x = 4 + (f * 232 / 100);

            Gfx_Rect(x, row0 + 14 + 148, 1, 4, GFX_COLOR_DIM);
        }
    }

    /* 谱线：每个 bin 画成一条竖线，幅度用 sqrt 压缩（人眼看振动都这么看） */
    if (Gfx_Visible(row0 + 14, 148) != 0) {
        const int base_y = row0 + 14 + 147;
        const uint32_t bin_per_px = FFT_BINS / 232u;   /* 512 bin / 232 px */

        for (int x = 0; x < 232; x++) {
            uint32_t b0 = (uint32_t)x * bin_per_px;
            uint32_t b1 = b0 + (bin_per_px ? bin_per_px : 1u);
            float v = 0.0f;

            for (uint32_t b = b0; (b < b1) && (b < FFT_BINS); b++) {
                if (mag[b] > v) {
                    v = mag[b];
                }
            }
            /* 0..1000 mg → 0..146 px（sqrt 压缩） */
            {
                int h = (int)(15.0f * Fm_Sqrtf(v));

                if (h > 146) {
                    h = 146;
                }
                if (h > 0) {
                    Gfx_Rect(4 + x, base_y - h, 1, h, GFX_COLOR_ACCENT);
                }
            }
        }
    }

    fmt_fixed(buf, (int32_t)g_fft_live_peak_mg, 0, 5);
    text_if_visible(4, row0 + 166, "peak", GFX_TEXT_SCALE_SMALL, GFX_COLOR_FG);
    text_if_visible(40, row0 + 166, buf, GFX_TEXT_SCALE_SMALL, GFX_COLOR_WARN);
    fmt_fixed(buf, (int32_t)(g_fft_live_peak_hz * 10.0f), 1, 6);
    text_if_visible(96, row0 + 166, buf, GFX_TEXT_SCALE_SMALL, GFX_COLOR_WARN);
    text_if_visible(150, row0 + 166, "Hz  mg", GFX_TEXT_SCALE_SMALL, GFX_COLOR_DIM);
    (void)y;
}

/* ------------------------------------------------------------------ 绘制一页 */

/** @brief 整屏重画一页（换页/启动时用，连标题栏与页脚一起铺） */
/**
  * @brief 一页里"会变化"的纵向区间
  * @note  标题栏（0..13）与页脚（228..239）是静态的，不必每帧重刷。
  *        只推这一段能直接把推屏字节数减半——实测一页 61 ms 里 55 ms 是推屏。
  */
static void ui_page_band(uint32_t page, int *y0, int *y1)
{
    if (page == 3u) {               /* 频谱页：坐标轴 + 谱线 + 峰值读数 */
        *y0 = 16;
        *y1 = 208;
    } else if (page == 2u) {        /* 采样状态：5 行数值 */
        *y0 = 16;
        *y1 = 160;
    } else {                        /* 环境 / 振动：数值行 + 色条 */
        *y0 = 16;
        *y1 = 160;
    }
}

/**
  * @brief 画一页的 [y0, y1) 纵向区间并推给屏
  * @note  条带粒度是 GFX_STRIP_ROWS，所以实际刷的区间会按条带对齐向外取整。
  */
static int ui_draw_range(uint32_t page, int y0, int y1)
{
    uint32_t t0 = DWT_NowCycles();
    uint32_t draw_cyc = 0u;
    uint32_t flush_cyc = 0u;
    int strip_first = y0 / GFX_STRIP_ROWS;
    int strip_last = (y1 + GFX_STRIP_ROWS - 1) / GFX_STRIP_ROWS;

    if (strip_last > GFX_STRIP_COUNT) {
        strip_last = GFX_STRIP_COUNT;
    }

    for (int strip = strip_first; strip < strip_last; strip++) {
        const int y = strip * GFX_STRIP_ROWS;
        uint32_t mark = DWT_NowCycles();

        /* Gfx_Begin() 已经把整条清成背景色（0 = 黑），不要再画一遍底色：
         * 那等于每页多刷一次整屏，实测占整页耗时的三分之一。 */
        Gfx_Begin(y);

        /* 顶部标题条与底部状态条：跨越的条带各自画自己那一段 */
        if (Gfx_Visible(0, 14) != 0) {
            Gfx_Rect(0, 0, GFX_W, 14, GFX_COLOR_DIM);
        }
        if (Gfx_Visible(GFX_H - 12, 12) != 0) {
            Gfx_Rect(0, GFX_H - 12, GFX_W, 12, GFX_COLOR_DIM);
        }

        text_if_visible(4, 3, "SPARK1 DATALOGGER", GFX_TEXT_SCALE_SMALL, GFX_COLOR_FG);
        /* 当前刷新率显示在标题栏右侧：不显示的话，按 DOWN 改了档位也看不出来 */
        {
            char hz[8];
            int n = 0;
            uint32_t v = g_ui_refresh_hz;

            if (v >= 10u) {
                hz[n++] = (char)('0' + (char)((v / 10u) % 10u));
            }
            hz[n++] = (char)('0' + (char)(v % 10u));
            hz[n++] = 'H'; hz[n++] = 'z';
            hz[n] = '\0';
            text_if_visible(196, 3, hz, GFX_TEXT_SCALE_SMALL, GFX_COLOR_WARN);
        }
        {
            char p[10];
            int n = 0;

            p[n++] = 'p'; p[n++] = 'a'; p[n++] = 'g'; p[n++] = 'e';
            p[n++] = ' ';
            p[n++] = (char)('1' + (char)page);
            p[n] = '\0';
            text_if_visible(4, GFX_H - 10, p, GFX_TEXT_SCALE_SMALL, GFX_COLOR_FG);
        }
        /* 底部常驻操作提示：按键功能得让人看得见。
         * 不然"按一下屏就黑"只会被当成死机——这一点是实测踩出来的。 */
        text_if_visible(60, GFX_H - 10, "L/R:page  UP/DOWN:rate",
                        GFX_TEXT_SCALE_SMALL, GFX_COLOR_DIM);

        switch (page) {
        case 0: page_env(y, 18); break;
        case 1: page_vib(y, 18); break;
        case 2: page_stat(y, 18); break;
        default: page_spectrum(y, 18); break;
        }

        draw_cyc += DWT_NowCycles() - mark;

        mark = DWT_NowCycles();
        Gfx_Flush();
        flush_cyc += DWT_NowCycles() - mark;
    }

    g_ui_draw_us  = draw_cyc / DWT_CyclesPerUs();
    g_ui_flush_us = flush_cyc / DWT_CyclesPerUs();
    g_ui_frame_us = (DWT_NowCycles() - t0) / DWT_CyclesPerUs();
    (void)page;
    return 0;
}

/* ------------------------------------------------------------------ 配置持久化 */

/*
 * 存的就是界面的三个设置：页号、刷新率档、背光。带上 magic 与版本号，
 * 以后加字段时按版本号处理旧记录。
 *
 * ⚠️ 保存会写 Flash：一条记录约 3 ms（CPU 停住取指），扇区写满时还要擦除
 *    128 KB（约 1~2 秒）。所以只在用户按键改变设置后保存，不做周期保存。
 */
#define UI_CFG_MAGIC    0x314C4453u     /* "SDL1" */
/* 版本 2：刷新率档位改成 15/10/2 Hz，且页号不再持久化。
 * 旧记录被忽略，上电回到默认（页 0、10 Hz、背光开）。 */
#define UI_CFG_VERSION  3u

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t page;
    uint32_t rate;
} ui_cfg_t;

/** @brief 把当前状态写进 Flash */
static void ui_settings_save(void)
{
    ui_cfg_t cfg;
    const uint32_t st = s_ui_state;

    cfg.magic   = UI_CFG_MAGIC;
    cfg.version = UI_CFG_VERSION;
    cfg.page    = 0u;                   /* 页号不持久化，见 ui_settings_load() */
    cfg.rate    = (st >> UI_RATE_SHIFT) & UI_RATE_MASK;

    g_ui_cfg_status = Cfg_Save(&cfg, sizeof(cfg));
    g_ui_cfg_saves++;
}

/**
  * @brief 从 Flash 读回设置
  * @return 1 = 读到了有效配置并已应用；0 = 没有配置（调用者用默认值）
  */
static int ui_settings_load(void)
{
    ui_cfg_t cfg;
    uint32_t len = 0u;

    if (Cfg_Load(&cfg, sizeof(cfg), &len) != CFG_OK) {
        return 0;
    }
    if ((len != sizeof(cfg)) || (cfg.magic != UI_CFG_MAGIC) ||
        (cfg.version != UI_CFG_VERSION)) {
        return 0;
    }
    if ((cfg.page >= UI_PAGE_COUNT) || (cfg.rate > 2u)) {
        return 0;
    }

    /* 页号不持久化：每次上电从第 0 页（环境）开始。页号是"看到哪里"，
     * 不是设置；持久化它会让上电后停在上次那一页（例如几乎不动的频谱页），
     * 看起来像"显示不刷新了"——实测就出现过这种误解。 */
    g_ui_cfg_page = cfg.page;
    g_ui_cfg_rate = (int32_t)cfg.rate;

    /* 背光固定常亮：4 个键里没有富余给背光，而屏是唯一输出，
     * 灭了只会让人以为死机。要省电再另设组合键。 */
    s_ui_state = (UI_PAGE_MASK & 0u) |
                 ((cfg.rate & UI_RATE_MASK) << UI_RATE_SHIFT) |
                 UI_BACKLIGHT_BIT |
                 UI_DIRTY_BIT;
    Lcd_Backlight(1);
    return 1;
}

/** @brief 只刷动态区间（常态：每帧走这条） */
static int ui_draw_page(uint32_t page)
{
    int y0 = 0;
    int y1 = 0;

    ui_page_band(page, &y0, &y1);
    return ui_draw_range(page, y0, y1);
}

/** @brief 整屏重画（换页、启动时用，把标题栏与页脚也铺好） */
static int ui_draw_full_page(uint32_t page)
{
    return ui_draw_range(page, 0, (int)GFX_H);
}

/* ------------------------------------------------------------------ 任务 */

static void Task_Ui(void *pdata)
{
    (void)pdata;

    uint32_t last_page = 0xFFFFFFFFu;
    uint32_t last_rate = 0xFFFFFFFFu;
    int force_full = 1;

    /* 统计任务初始化：OSStatInit() 必须由"已经开始调度"的任务调用一次，
     * 之后 OSStatRdy / OSCPUUsage 才有意义（LED 演示固件是在 Task_LED 里调的）。
     * 放在界面任务里是因为它一启动就会跑。 */
    OSStatInit();

    for (;;) {
        const uint32_t st = s_ui_state;
        const uint32_t page = st & UI_PAGE_MASK;
        const uint32_t rate = (st >> UI_RATE_SHIFT) & UI_RATE_MASK;
        const uint32_t hz = s_rate_hz[(rate < 3u) ? rate : 0u];
        const uint32_t period_ms = (1000u / hz);

        g_ui_loops++;

        /* 频谱：每 1 秒算一次（约 2.7 ms），与当前显示哪一页无关——
         * 这样切到频谱页时画面立刻是满的 */
        if ((Fft_Ready() != 0) && (hz != 0u) && ((g_ui_loops % hz) == 0u)) {
            float peak = 0.0f;
            uint32_t bin;

            if (Fft_Compute(s_fft_mag) == 0) {
                bin = Fft_PeakBin(s_fft_mag, &peak);
                g_fft_live_peak_hz = (float)bin * FFT_BIN_HZ;
                g_fft_live_peak_mg = peak;
            }
        }

        /* 刷新率先更新再画：标题栏显示的是 g_ui_refresh_hz，
         * 顺序反了会一直显示上一档的值。 */
        g_ui_refresh_hz = hz;

        /* 页面显示的是实时数据，所以每轮都重画动态区间；
         * 换页、换档或刚启动时整屏重画一次，把标题栏与页脚也铺好。
         * 档位必须触发整屏重画——25Hz 那几个字在标题栏里，不在动态区间中，
         * 否则按 UP/DOWN 改了档位，屏幕上的数字却一直是旧的（实测踩过）。 */
        if ((page != last_page) || (rate != last_rate) || (force_full != 0)) {
            (void)ui_draw_full_page(page);
            g_ui_full_redraws++;
            last_page = page;
            last_rate = rate;
            force_full = 0;
        } else {
            (void)ui_draw_page(page);
        }
        g_ui_page = page;
        g_ui_pages++;
        s_ui_state = s_ui_state & ~UI_DIRTY_BIT;

        OSTimeDly((INT16U)(period_ms ? period_ms : 1u));
    }
}

/**
  * @brief 把一个按键事件应用到状态字上
  * @note  抽成函数是为了让自检能直接走同一段状态迁移（按键本身要靠人按，
  *        但"按了以后状态怎么变"可以用软件验证）。
  */
static void ui_apply_event(key_event_t ev)
{
    uint32_t st = s_ui_state;
    uint32_t page = st & UI_PAGE_MASK;
    uint32_t rate = (st >> UI_RATE_SHIFT) & UI_RATE_MASK;

    switch (ev) {
    case KEY_EVENT_KEY0:                                /* LEFT：上一页 */
        page = (page == 0u) ? (UI_PAGE_COUNT - 1u) : (page - 1u);
        break;
    case KEY_EVENT_KEY2:                                /* RIGHT：下一页 */
        page = (page + 1u) % UI_PAGE_COUNT;
        break;
    case KEY_EVENT_KEY1:                                /* DOWN：刷新率变慢一档 */
        rate = (rate + 1u) % UI_RATE_COUNT;
        g_ui_rate_changes++;
        break;
    case KEY_EVENT_UP:                                  /* UP：刷新率变快一档 */
        rate = (rate == 0u) ? (UI_RATE_COUNT - 1u) : (rate - 1u);
        g_ui_rate_changes++;
        break;
    default:
        return;
    }

    s_ui_state = (st & ~(UI_PAGE_MASK | (UI_RATE_MASK << UI_RATE_SHIFT))) |
                 (page & UI_PAGE_MASK) |
                 ((rate & UI_RATE_MASK) << UI_RATE_SHIFT) |
                 UI_DIRTY_BIT;
    g_ui_key_events++;
}

static void Task_Key(void *pdata)
{
    (void)pdata;

    for (;;) {
        key_event_t ev = KEY_Scan();

        g_ui_key_raw_last = KEY_ReadRaw();

        if (ev != KEY_EVENT_NONE) {
            /* 先记日志再处理：万一某个动作把系统搞挂了，原因还留在这里 */
            g_ui_key_log[g_ui_key_log_idx % 16u] =
                ((uint32_t)ev << 8) | (uint32_t)g_ui_key_raw_last;
            g_ui_key_log_idx++;

            ui_apply_event(ev);
            ui_settings_save();     /* 约 3 ms 的 Flash 写，发生在按键之后 */
        }

        OSTimeDlyHMSM(0u, 0u, 0u, KEY_SCAN_PERIOD_MS);
    }
}

/* ------------------------------------------------------------------ 初始化 */

/** @brief 界面状态机自检：不依赖人按键，直接跑状态迁移 */
static int ui_state_selftest(void)
{
    uint32_t ok = 1u;
    uint32_t page;
    uint32_t rate;

    /* 起始：第 0 页、10 Hz（档位 1） */
    s_ui_state = 0u | (1u << UI_RATE_SHIFT) | UI_BACKLIGHT_BIT;

    ui_apply_event(KEY_EVENT_KEY2);                 /* 下一页 → 1 */
    page = s_ui_state & UI_PAGE_MASK;
    ok &= (page == 1u) ? 1u : 0u;

    ui_apply_event(KEY_EVENT_KEY2);                 /* 下一页 → 2 */
    page = s_ui_state & UI_PAGE_MASK;
    ok &= (page == 2u) ? 1u : 0u;

    ui_apply_event(KEY_EVENT_KEY2);                 /* 下一页 → 3（频谱） */
    page = s_ui_state & UI_PAGE_MASK;
    ok &= (page == 3u) ? 1u : 0u;

    ui_apply_event(KEY_EVENT_KEY2);                 /* 下一页 → 回 0 */
    page = s_ui_state & UI_PAGE_MASK;
    ok &= (page == 0u) ? 1u : 0u;

    ui_apply_event(KEY_EVENT_KEY0);                 /* 上一页 → 3 */
    page = s_ui_state & UI_PAGE_MASK;
    ok &= (page == 3u) ? 1u : 0u;

    ui_apply_event(KEY_EVENT_KEY1);                 /* DOWN → 档位 2（最慢） */
    rate = (s_ui_state >> UI_RATE_SHIFT) & UI_RATE_MASK;
    ok &= (rate == 2u) ? 1u : 0u;

    ui_apply_event(KEY_EVENT_UP);                   /* UP → 回到档位 1 */
    rate = (s_ui_state >> UI_RATE_SHIFT) & UI_RATE_MASK;
    ok &= (rate == 1u) ? 1u : 0u;

    g_ui_selftest_steps = 7u;
    g_ui_selftest_ok = (int32_t)ok;

    /* 复位到默认状态：第 0 页、10 Hz、背光开 */
    s_ui_state = 0u | (1u << UI_RATE_SHIFT) | UI_BACKLIGHT_BIT | UI_DIRTY_BIT;
    return (ok != 0u) ? 0 : -1;
}

int Ui_Init(void)
{
    /* 初始状态：第 0 页、10 Hz、背光开、需要重画 */
    s_ui_state = (0u & UI_PAGE_MASK) | ((1u & UI_RATE_MASK) << UI_RATE_SHIFT) |
                 UI_BACKLIGHT_BIT | UI_DIRTY_BIT;

    Lcd_Backlight(1);
    (void)ui_state_selftest();

    Fft_Init();

    /* 记下复位原因再清标志：RCC_CSR 的各位"置位后只能软件清"，
     * 不清的话下次看到的是累积值，分不清这一次是什么原因 */
    g_ui_boot_csr = RCC->CSR;
    RCC->CSR |= RCC_CSR_RMVF;

    (void)Cfg_Init();
    g_ui_cfg_page = 0xFFFFFFFFu;
    g_ui_cfg_rate = -1;
    g_ui_cfg_loaded = ui_settings_load();
    if (g_ui_cfg_loaded == 0) {
        /* 第一次上电（或扇区被擦过）：把刚恢复的默认值存下来 */
        ui_settings_save();
    }

    if (Gfx_Init(DEVICE_GET(dev_lcd)) != 0) {
        g_ui_err++;
        return -1;
    }

    /* 单独量一次整屏填充：这时还没有任务在跑，能干净地反映 FSMC 写吞吐。
     * 与运行中测到的 flush 对比，可以区分"FSMC 慢"与"被采样任务抢占"。 */
    {
        uint32_t t0 = DWT_NowCycles();

        (void)display_clear(DEVICE_GET(dev_lcd), DISPLAY_BLACK);
        g_ui_clear_us = (DWT_NowCycles() - t0) / DWT_CyclesPerUs();
    }

    if (OSTaskCreate(Task_Ui, (void *)0, &s_stk_ui[SAMPLE_TASK_STK_SIZE - 1],
                     UI_TASK_PRIO) != OS_ERR_NONE) {
        return -1;
    }
    if (OSTaskCreate(Task_Key, (void *)0, &s_stk_key[SAMPLE_TASK_STK_SIZE - 1],
                     KEY_TASK_PRIO) != OS_ERR_NONE) {
        return -1;
    }
    return 0;
}

SYS_INIT(Ui_Init, APPLICATION, 20);
