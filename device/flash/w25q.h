/**
  ******************************************************************************
  * @file    w25q.h
  * @brief   Winbond W25Q64（64 Mbit = 8 MB SPI NOR Flash）驱动
  *
  *          板载在 SPI2 上：SCK=PB13、MISO=PC2、MOSI=PC3、CS=PB12（普通 GPIO）。
  *          片选由本驱动拉，引脚只在 board/devices.c 里给出。
  *
  *          擦除粒度：4 KB 扇区（0x20）/ 64 KB 块（0xD8）。写之前必须擦，
  *          这是 NOR 的规矩——不能原地改字节。
  ******************************************************************************
  */

#ifndef DEVICE_FLASH_W25Q_H_
#define DEVICE_FLASH_W25Q_H_

#include <stddef.h>
#include <stdint.h>

#include "device/device.h"
#include "device/spi/spi.h"

#ifdef __cplusplus
extern "C" {
#endif

#define W25Q_SIZE           (8u * 1024u * 1024u)
#define W25Q_SECTOR_SIZE    4096u
#define W25Q_PAGE_SIZE      256u
#define W25Q_SECTOR_COUNT   (W25Q_SIZE / W25Q_SECTOR_SIZE)      /* 2048 个扇区 */
#define W25Q_JEDEC_W25Q64   0xEF4017u                          /* 厂商 0xEF、容量 0x17 */

/* 命令 */
#define W25Q_CMD_WRITE_ENABLE   0x06u
#define W25Q_CMD_READ_STATUS1   0x05u
#define W25Q_CMD_READ_DATA      0x03u
#define W25Q_CMD_PAGE_PROGRAM   0x02u
#define W25Q_CMD_SECTOR_ERASE   0x20u
#define W25Q_CMD_CHIP_ERASE     0xC7u
#define W25Q_CMD_JEDEC_ID       0x9Fu

/** @brief 每实例的常量配置 */
struct w25q_config {
    const struct device *spi;       /* 挂在哪条 SPI 总线上 */
    const struct device *cs_gpio;   /* 片选所在的端口设备 */
    uint32_t             cs_pin;    /* 片选引脚掩码 */
    uint32_t             jedec_id;  /* 期望的 JEDEC ID（W25Q64 = 0xEF4017） */
};

/** @brief 每实例的可变数据 */
struct w25q_data {
    uint32_t jedec_id;              /* 初始化时读到的实际 ID */
    uint8_t  ready;                 /* 1 = 初始化成功 */
};

int w25q_init(const struct device *dev);

/** @brief 读 JEDEC ID（三字节合成，普通读得到的就是 0xEF4017） */
uint32_t w25q_jedec_id(const struct device *dev);

/** @brief 读任意长度（跨越扇区边界没问题） */
int w25q_read(const struct device *dev, uint32_t addr, uint8_t *buf, size_t len);

/** @brief 写一页（len ≤ 256，且不能跨页边界；调用者保证已擦除） */
int w25q_page_program(const struct device *dev, uint32_t addr, const uint8_t *buf, size_t len);

/** @brief 擦除一个 4 KB 扇区 */
int w25q_sector_erase(const struct device *dev, uint32_t addr);

/** @brief 等芯片内部操作完成（写/擦） */
int w25q_wait_ready(const struct device *dev, uint32_t timeout_ms);

extern const struct device *const w25q_dev;   /* 预留给应用层的便捷指针（未使用时为 NULL） */

#ifdef __cplusplus
}
#endif

#endif /* DEVICE_FLASH_W25Q_H_ */
