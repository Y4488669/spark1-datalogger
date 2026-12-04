/**
  ******************************************************************************
  * @file    st7789v.h
  * @brief   Sitronix ST7789V3 240×240 屏（8080 8 位并口）
  *
  *          初始化序列取 Zephyr 侧 display_st7789v.c 与星火一号 SDK 的
  *          drv_lcd.c 共同验证过的参数（porch/cmd2en/pwctrl/gamma/ram/rgb）。
  *
  *          **这块板子的 NOE 也接到了 FSMC**，所以可以读回：
  *            st7789v_read_id()  读 0x04，用于确认屏真的在总线上；
  *            st7789v_read_ram() 读 GRAM（0x2E），用于"写完再读回来比对"的自检。
  *          这样显示效果不必靠人眼确认。
  ******************************************************************************
  */

#ifndef DEVICE_DISPLAY_ST7789V_H_
#define DEVICE_DISPLAY_ST7789V_H_

#include "device/device.h"
#include "device/display/display.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 命令 */
#define ST7789V_CMD_NOP         0x00u
#define ST7789V_CMD_SW_RESET    0x01u
#define ST7789V_CMD_RDDID       0x04u
#define ST7789V_CMD_RDDST       0x09u
#define ST7789V_CMD_SLEEP_OUT   0x11u
#define ST7789V_CMD_INV_ON      0x21u
#define ST7789V_CMD_GAMSET      0x26u
#define ST7789V_CMD_DISP_ON     0x29u
#define ST7789V_CMD_CASET       0x2Au
#define ST7789V_CMD_RASET       0x2Bu
#define ST7789V_CMD_RAMWR       0x2Cu
#define ST7789V_CMD_RAMRD       0x2Eu
#define ST7789V_CMD_TEON        0x35u
#define ST7789V_CMD_MADCTL      0x36u
#define ST7789V_CMD_COLMOD      0x3Au
#define ST7789V_CMD_RAMCTRL     0xB0u
#define ST7789V_CMD_RGBCTRL     0xB1u
#define ST7789V_CMD_PORCTRL     0xB2u
#define ST7789V_CMD_GCTRL       0xB7u
#define ST7789V_CMD_DGMEN       0xBAu
#define ST7789V_CMD_VCOMS       0xBBu
#define ST7789V_CMD_LCMCTRL     0xC0u
#define ST7789V_CMD_VDVVRHEN    0xC2u
#define ST7789V_CMD_VRH          0xC3u
#define ST7789V_CMD_VDS          0xC4u
#define ST7789V_CMD_FRCTRL2      0xC6u
#define ST7789V_CMD_PWCTRL1      0xD0u
#define ST7789V_CMD_CMD2EN       0xDFu
#define ST7789V_CMD_PVGAMCTRL    0xE0u
#define ST7789V_CMD_NVGAMCTRL    0xE1u

/** @brief 每实例的常量配置 */
struct st7789v_config {
    struct display_config base;    /* 必须放第一个：驱动按它取窗口尺寸 */
    uint8_t  ready_ms;             /* 上电到能收命令的等待 */
};

/** @brief 每实例的可变数据 */
struct st7789v_data {
    uint8_t id[3];                 /* RDDID 读回的三字节，供排障 */
    uint8_t id_ok;                 /* 1 = 读回值看起来像 ST7789 */
};

int st7789v_init(const struct device *dev);

extern const struct display_driver_api st7789v_api;

/** @brief 打开 TE（撕裂同步）输出：只在 V-blanking 期间给脉冲 */
int st7789v_te_enable(const struct device *dev);

/** @brief 读 RDDID（0x04），结果存进 data->id；返回 0 表示读到了非全 0/全 FF */
int st7789v_read_id(const struct device *dev);

/**
  * @brief 读回 GRAM 的一块矩形（0x2E）
  * @param out 长度 w*h 的缓冲区（RGB565）
  * @note  8080 8 位模式下读第一个字节通常是空转字节，驱动已按实测丢弃。
  */
int st7789v_read_ram(const struct device *dev, uint16_t x, uint16_t y,
                     uint16_t w, uint16_t h, uint16_t *out);

#ifdef __cplusplus
}
#endif

#endif /* DEVICE_DISPLAY_ST7789V_H_ */
