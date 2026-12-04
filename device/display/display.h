/**
  ******************************************************************************
  * @file    display.h
  * @brief   display 子系统 API（照 Zephyr display API 的极简子集）
  *
  *          只做本工程要用的两件事：往任意矩形写像素、把矩形填成单色。
  *          Zephyr 的 display API 还有 flush 回调、双缓冲、多图层、像素格式协商，
  *          这里都没有——屏幕只有一块 GRAM，写完就显示。
  *
  *          颜色一律 RGB565（16 位）。
  ******************************************************************************
  */

#ifndef DEVICE_DISPLAY_DISPLAY_H_
#define DEVICE_DISPLAY_DISPLAY_H_

#include <stdint.h>

#include "device/device.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief RGB565 颜色（每位 5/6/5） */
#define DISPLAY_RGB565(r, g, b)                                                 \
    ((uint16_t)((((uint16_t)(r) & 0x1Fu) << 11) |                               \
                (((uint16_t)(g) & 0x3Fu) << 5) |                                \
                (((uint16_t)(b) & 0x1Fu))))

#define DISPLAY_BLACK   DISPLAY_RGB565(0, 0, 0)
#define DISPLAY_WHITE   DISPLAY_RGB565(31, 63, 31)
#define DISPLAY_RED     DISPLAY_RGB565(31, 0, 0)
#define DISPLAY_GREEN   DISPLAY_RGB565(0, 63, 0)
#define DISPLAY_BLUE    DISPLAY_RGB565(0, 0, 31)
#define DISPLAY_YELLOW  DISPLAY_RGB565(31, 63, 0)
#define DISPLAY_CYAN    DISPLAY_RGB565(0, 63, 31)
#define DISPLAY_GRAY    DISPLAY_RGB565(16, 32, 16)

/** @brief 每实例的常量配置 */
struct display_config {
    uint32_t cmd_addr;      /* 命令窗基址（RS=0） */
    uint32_t data_addr;     /* 数据窗基址（RS=1） */
    uint16_t width;
    uint16_t height;
    uint16_t x_offset;      /* 面板可视区在 GRAM 里的偏移 */
    uint16_t y_offset;
};

typedef int (*display_write_t)(const struct device *dev, uint16_t x, uint16_t y,
                               uint16_t w, uint16_t h, const uint16_t *pixels);
/* 同上，但像素已经是**线上字节序**（每个像素 hi, lo 两字节连续排）。
 * 8080 8 位总线上的写就是"按字节顺序丢出去"，用这个接口推屏可以退化成纯拷贝：
 * 实测比逐像素移位快 3~4 倍（整屏 13.4 ms vs 54 ms）。 */
typedef int (*display_write_be_t)(const struct device *dev, uint16_t x, uint16_t y,
                                  uint16_t w, uint16_t h, const uint8_t *be_pixels);
typedef int (*display_fill_t)(const struct device *dev, uint16_t x, uint16_t y,
                              uint16_t w, uint16_t h, uint16_t color);

struct display_driver_api {
    display_write_t    write;     /* 写像素块，pixels 按行优先（uint16） */
    display_write_be_t write_be;  /* 同上，但已按线上字节序排好 */
    display_fill_t     fill;      /* 填单色 */
};

/** @brief 往 (x,y) 起、宽 w 高 h 的矩形写像素（pixels 长度 = w*h） */
static inline int display_write(const struct device *dev, uint16_t x, uint16_t y,
                                uint16_t w, uint16_t h, const uint16_t *pixels)
{
    const struct display_driver_api *api;

    if ((dev == NULL) || (dev->api == NULL)) {
        return -1;
    }
    api = (const struct display_driver_api *)dev->api;
    return api->write(dev, x, y, w, h, pixels);
}

/** @brief 写已是线上字节序的像素块（2*w*h 字节，每像素 hi 在前） */
static inline int display_write_be(const struct device *dev, uint16_t x, uint16_t y,
                                   uint16_t w, uint16_t h, const uint8_t *be_pixels)
{
    const struct display_driver_api *api;

    if ((dev == NULL) || (dev->api == NULL)) {
        return -1;
    }
    api = (const struct display_driver_api *)dev->api;
    return api->write_be(dev, x, y, w, h, be_pixels);
}

/** @brief 把矩形填成单色 */
static inline int display_fill(const struct device *dev, uint16_t x, uint16_t y,
                               uint16_t w, uint16_t h, uint16_t color)
{
    const struct display_driver_api *api;

    if ((dev == NULL) || (dev->api == NULL)) {
        return -1;
    }
    api = (const struct display_driver_api *)dev->api;
    return api->fill(dev, x, y, w, h, color);
}

/** @brief 全屏填色 */
static inline int display_clear(const struct device *dev, uint16_t color)
{
    const struct display_config *cfg = (const struct display_config *)dev->config;

    return display_fill(dev, 0u, 0u, cfg->width, cfg->height, color);
}

#ifdef __cplusplus
}
#endif

#endif /* DEVICE_DISPLAY_DISPLAY_H_ */
