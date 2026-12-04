/**
  ******************************************************************************
  * @file    st7789v.c
  * @brief   ST7789V3 驱动：8080 8 位并口写命令/写像素，可读回 GRAM 自检
  *
  *          8 位总线上的 16 位色：每个像素写两次，先高字节后低字节
  *          （COLMOD = 0x65 就是 RGB565 over 8-bit bus）。
  *
  *          性能：一次 8 位写约 17 个 HCLK（地址建立 9 + 数据建立 8），
  *          168 MHz 下约 100 ns；240×240×2 = 115200 次写 ≈ 12 ms 一帧。
  *
  *          NOE 也接到了 FSMC，所以可以读回：RDDID 确认屏在总线上，
  *          RAMRD 读 GRAM 用来做"写完再读回来比对"的自检。
  ******************************************************************************
  */

#include "stm32f4xx_hal.h"

#include "device/display/st7789v.h"

#include "board/delay.h"

/* ---------------------------------------------------------------- 总线原语 */
/* 直接写地址窗：FSMC 自己产生 NE3/NWE/A18 时序，不需要 HAL 参与 */

static inline void lcd_write_cmd(const struct st7789v_config *cfg, uint8_t cmd)
{
    *(volatile uint8_t *)cfg->base.cmd_addr = cmd;
}

static inline void lcd_write_data(const struct st7789v_config *cfg, uint8_t data)
{
    *(volatile uint8_t *)cfg->base.data_addr = data;
}

static inline uint8_t lcd_read_data(const struct st7789v_config *cfg)
{
    return *(volatile uint8_t *)cfg->base.data_addr;
}

/** @brief 发命令 + 若干参数（params 为 NULL 表示无参数） */
static void st7789v_cmd(const struct st7789v_config *cfg, uint8_t cmd,
                        const uint8_t *params, uint32_t len)
{
    lcd_write_cmd(cfg, cmd);
    for (uint32_t i = 0; i < len; i++) {
        lcd_write_data(cfg, params[i]);
    }
}

static void st7789v_cmd1(const struct st7789v_config *cfg, uint8_t cmd, uint8_t p)
{
    st7789v_cmd(cfg, cmd, &p, 1u);
}

/** @brief 设置写入窗口（CASET/RASET），之后 RAMWR 从窗口左上角开始填 */
static void st7789v_set_window(const struct st7789v_config *cfg, uint16_t x, uint16_t y,
                               uint16_t w, uint16_t h)
{
    uint16_t x0 = (uint16_t)(x + cfg->base.x_offset);
    uint16_t y0 = (uint16_t)(y + cfg->base.y_offset);
    uint16_t x1 = (uint16_t)(x0 + w - 1u);
    uint16_t y1 = (uint16_t)(y0 + h - 1u);
    uint8_t p[4];

    p[0] = (uint8_t)(x0 >> 8); p[1] = (uint8_t)(x0 & 0xFFu);
    p[2] = (uint8_t)(x1 >> 8); p[3] = (uint8_t)(x1 & 0xFFu);
    st7789v_cmd(cfg, ST7789V_CMD_CASET, p, 4u);

    p[0] = (uint8_t)(y0 >> 8); p[1] = (uint8_t)(y0 & 0xFFu);
    p[2] = (uint8_t)(y1 >> 8); p[3] = (uint8_t)(y1 & 0xFFu);
    st7789v_cmd(cfg, ST7789V_CMD_RASET, p, 4u);
}

/* ---------------------------------------------------------------- 初始化 */

int st7789v_init(const struct device *dev)
{
    const struct st7789v_config *cfg = (const struct st7789v_config *)dev->config;
    struct st7789v_data         *data = (struct st7789v_data *)dev->data;

    /* 参数取 Zephyr 侧 display_st7789v.c 与星火一号 SDK drv_lcd.c 的公共值 */
    static const uint8_t cmd2en[4]  = { 0x5Au, 0x69u, 0x02u, 0x01u };
    static const uint8_t porch[5]   = { 0x0Cu, 0x0Cu, 0x00u, 0x33u, 0x33u };
    static const uint8_t pwctrl1[2] = { 0xA4u, 0xA1u };
    static const uint8_t pvgam[14]  = { 0xD0u, 0x04u, 0x0Du, 0x11u, 0x13u, 0x2Bu, 0x3Fu,
                                        0x54u, 0x4Cu, 0x18u, 0x0Du, 0x0Bu, 0x1Fu, 0x23u };
    static const uint8_t nvgam[14]  = { 0xD0u, 0x04u, 0x0Cu, 0x11u, 0x13u, 0x2Cu, 0x3Fu,
                                        0x44u, 0x51u, 0x2Fu, 0x1Fu, 0x1Fu, 0x20u, 0x23u };
    static const uint8_t ramctl[2]  = { 0x00u, 0xF0u };
    static const uint8_t rgbctl[3]  = { 0xCDu, 0x08u, 0x14u };

    if ((cfg == NULL) || (data == NULL)) {
        return -1;
    }

    /* 硬复位由板级做过（Lcd_Bus_Init），这里再软复位一次：
     * 热启动时屏可能停在上一帧的配置里，软复位让它回到已知状态。 */
    Delay_Ms(cfg->ready_ms);
    st7789v_cmd(cfg, ST7789V_CMD_SW_RESET, NULL, 0u);
    Delay_Ms(120u);

    st7789v_cmd(cfg, ST7789V_CMD_SLEEP_OUT, NULL, 0u);
    Delay_Ms(120u);

    st7789v_cmd(cfg, ST7789V_CMD_CMD2EN, cmd2en, sizeof(cmd2en));
    st7789v_cmd(cfg, ST7789V_CMD_PORCTRL, porch, sizeof(porch));

    st7789v_cmd1(cfg, ST7789V_CMD_DGMEN, 0x00u);      /* 数字 gamma 关 */
    st7789v_cmd1(cfg, ST7789V_CMD_FRCTRL2, 0x0Fu);    /* 正常模式帧率 */
    st7789v_cmd1(cfg, ST7789V_CMD_GCTRL, 0x35u);
    st7789v_cmd1(cfg, ST7789V_CMD_VCOMS, 0x37u);

    st7789v_cmd1(cfg, ST7789V_CMD_VDVVRHEN, 0x01u);
    st7789v_cmd1(cfg, ST7789V_CMD_VRH, 0x12u);
    st7789v_cmd1(cfg, ST7789V_CMD_VDS, 0x20u);

    st7789v_cmd(cfg, ST7789V_CMD_PWCTRL1, pwctrl1, sizeof(pwctrl1));

    st7789v_cmd1(cfg, ST7789V_CMD_MADCTL, 0x00u);     /* 正常方向 */
    st7789v_cmd1(cfg, ST7789V_CMD_COLMOD, 0x65u);     /* RGB565 over 8-bit bus */
    st7789v_cmd1(cfg, ST7789V_CMD_LCMCTRL, 0x2Cu);
    st7789v_cmd1(cfg, ST7789V_CMD_GAMSET, 0x01u);
    st7789v_cmd(cfg, ST7789V_CMD_INV_ON, NULL, 0u);

    st7789v_cmd(cfg, ST7789V_CMD_PVGAMCTRL, pvgam, sizeof(pvgam));
    st7789v_cmd(cfg, ST7789V_CMD_NVGAMCTRL, nvgam, sizeof(nvgam));
    st7789v_cmd(cfg, ST7789V_CMD_RAMCTRL, ramctl, sizeof(ramctl));
    st7789v_cmd(cfg, ST7789V_CMD_RGBCTRL, rgbctl, sizeof(rgbctl));

    st7789v_cmd(cfg, ST7789V_CMD_DISP_ON, NULL, 0u);
    Delay_Ms(20u);

    data->id[0] = 0u;
    data->id[1] = 0u;
    data->id[2] = 0u;
    data->id_ok  = 0u;
    (void)st7789v_read_id(dev);                       /* 读不到也不影响显示 */
    return 0;
}

/* ---------------------------------------------------------------- 读写接口 */

int st7789v_te_enable(const struct device *dev)
{
    const struct st7789v_config *cfg = (const struct st7789v_config *)dev->config;

    if (cfg == NULL) {
        return -1;
    }
    /* 参数 0x00 = 只在 V-blanking（帧边界）输出脉冲 */
    st7789v_cmd1(cfg, ST7789V_CMD_TEON, 0x00u);
    return 0;
}

int st7789v_read_id(const struct device *dev)
{
    const struct st7789v_config *cfg = (const struct st7789v_config *)dev->config;
    struct st7789v_data         *data = (struct st7789v_data *)dev->data;
    uint8_t raw[4];
    uint8_t all_same = 1u;

    lcd_write_cmd(cfg, ST7789V_CMD_RDDID);
    /* 8080 模式下命令之后的第一个读通常是空转字节，按实测丢弃一个 */
    (void)lcd_read_data(cfg);
    for (uint32_t i = 0; i < sizeof(raw); i++) {
        raw[i] = lcd_read_data(cfg);
    }

    /* 取最后三字节作为 ID（前一个可能是空转） */
    data->id[0] = raw[1];
    data->id[1] = raw[2];
    data->id[2] = raw[3];

    for (uint32_t i = 1; i < sizeof(raw); i++) {
        if (raw[i] != raw[0]) {
            all_same = 0u;
            break;
        }
    }
    /* 全 0 或全 FF 说明读通路没工作（或屏没接），不算"读到 ID" */
    data->id_ok = ((all_same == 0u) &&
                   !((raw[1] == 0x00u) && (raw[2] == 0x00u) && (raw[3] == 0x00u)) &&
                   !((raw[1] == 0xFFu) && (raw[2] == 0xFFu) && (raw[3] == 0xFFu)))
                      ? 1u : 0u;
    return (data->id_ok != 0u) ? 0 : -1;
}

int st7789v_read_ram(const struct device *dev, uint16_t x, uint16_t y,
                     uint16_t w, uint16_t h, uint16_t *out)
{
    const struct st7789v_config *cfg = (const struct st7789v_config *)dev->config;
    uint32_t n = (uint32_t)w * (uint32_t)h;

    if ((out == NULL) || (n == 0u)) {
        return -1;
    }

    st7789v_set_window(cfg, x, y, w, h);
    lcd_write_cmd(cfg, ST7789V_CMD_RAMRD);

    /* 0x2E 之后先有若干空转字节，然后才是像素。丢掉第一个字节后
     * 按"高字节、低字节"配对读——这个顺序在 samples/lcd_test 里验证过。 */
    (void)lcd_read_data(cfg);
    for (uint32_t i = 0; i < n; i++) {
        uint8_t hi = lcd_read_data(cfg);
        uint8_t lo = lcd_read_data(cfg);

        out[i] = (uint16_t)(((uint16_t)hi << 8) | (uint16_t)lo);
    }
    return 0;
}

/* ---------------------------------------------------------------- 像素写入 */

static int st7789v_write(const struct device *dev, uint16_t x, uint16_t y,
                         uint16_t w, uint16_t h, const uint16_t *pixels)
{
    const struct st7789v_config *cfg = (const struct st7789v_config *)dev->config;
    volatile uint8_t *data_addr = (volatile uint8_t *)cfg->base.data_addr;
    uint32_t n = (uint32_t)w * (uint32_t)h;

    if ((pixels == NULL) || (n == 0u)) {
        return -1;
    }

    st7789v_set_window(cfg, x, y, w, h);
    lcd_write_cmd(cfg, ST7789V_CMD_RAMWR);
    for (uint32_t i = 0; i < n; i++) {
        data_addr[0] = (volatile uint8_t)(pixels[i] >> 8);
        data_addr[0] = (volatile uint8_t)(pixels[i] & 0xFFu);
    }
    return 0;
}

/**
  * @brief 推屏：源数据已经是线上字节序，逐字节丢出去
  * @note  与 st7789v_fill 同一种循环形状（一次 volatile 字节写），
  *        所以能跑到 FSMC 的物理上限。原先的 write 每个像素要做一次取数 +
  *        两次移位，实测慢 3~4 倍——整屏 54 ms 对 13.4 ms。
  */
static int st7789v_write_be(const struct device *dev, uint16_t x, uint16_t y,
                            uint16_t w, uint16_t h, const uint8_t *be_pixels)
{
    const struct st7789v_config *cfg = (const struct st7789v_config *)dev->config;
    volatile uint8_t *data_addr = (volatile uint8_t *)cfg->base.data_addr;
    uint32_t nbytes = (uint32_t)w * (uint32_t)h * 2u;

    if ((be_pixels == NULL) || (nbytes == 0u)) {
        return -1;
    }

    st7789v_set_window(cfg, x, y, w, h);
    lcd_write_cmd(cfg, ST7789V_CMD_RAMWR);
    for (uint32_t i = 0; i < nbytes; i++) {
        data_addr[0] = be_pixels[i];
    }
    return 0;
}

static int st7789v_fill(const struct device *dev, uint16_t x, uint16_t y,
                        uint16_t w, uint16_t h, uint16_t color)
{
    const struct st7789v_config *cfg = (const struct st7789v_config *)dev->config;
    volatile uint8_t *data_addr = (volatile uint8_t *)cfg->base.data_addr;
    uint32_t n = (uint32_t)w * (uint32_t)h;
    uint8_t hi = (uint8_t)(color >> 8);
    uint8_t lo = (uint8_t)(color & 0xFFu);

    if (n == 0u) {
        return -1;
    }

    st7789v_set_window(cfg, x, y, w, h);
    lcd_write_cmd(cfg, ST7789V_CMD_RAMWR);
    while (n-- != 0u) {
        data_addr[0] = hi;
        data_addr[0] = lo;
    }
    return 0;
}

const struct display_driver_api st7789v_api = {
    .write    = st7789v_write,
    .write_be = st7789v_write_be,
    .fill     = st7789v_fill,
};
