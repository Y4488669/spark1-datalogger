/**
  ******************************************************************************
  * @file    w25q.c
  * @brief   W25Q64 驱动（见 w25q.h）
  *
  *          每次操作的流程都是：拉低片选 → 发命令/地址 → 收发数据 → 拉高片选。
  *          片选必须在字节之间保持低电平，所以整条命令一次 spi_write 发完。
  ******************************************************************************
  */

#include "device/flash/w25q.h"

#include "board/delay.h"
#include "board/uart.h"

#include "device/gpio/gpio.h"

const struct device *const w25q_dev = NULL;

static inline void cs_low(const struct w25q_config *cfg)
{
    (void)gpio_pin_set(cfg->cs_gpio, cfg->cs_pin, 0);
}

static inline void cs_high(const struct w25q_config *cfg)
{
    (void)gpio_pin_set(cfg->cs_gpio, cfg->cs_pin, 1);
}

/** @brief 读状态寄存器 1（bit0 = BUSY，bit1 = WEL） */
static uint8_t w25q_status(const struct device *dev)
{
    const struct w25q_config *cfg = (const struct w25q_config *)dev->config;
    uint8_t tx[2] = { W25Q_CMD_READ_STATUS1, 0xFFu };
    uint8_t rx[2] = { 0u, 0u };

    cs_low(cfg);
    (void)spi_transceive(cfg->spi, tx, rx, sizeof(tx));
    cs_high(cfg);
    return rx[1];
}

static void w25q_write_enable(const struct device *dev)
{
    const struct w25q_config *cfg = (const struct w25q_config *)dev->config;
    uint8_t cmd = W25Q_CMD_WRITE_ENABLE;

    cs_low(cfg);
    (void)spi_write(cfg->spi, &cmd, 1u);
    cs_high(cfg);
}

int w25q_wait_ready(const struct device *dev, uint32_t timeout_ms)
{
    uint32_t elapsed = 0u;

    while ((w25q_status(dev) & 0x01u) != 0u) {
        if (elapsed >= timeout_ms) {
            return -1;
        }
        /* 用 Delay_Ms：任务态会让出 CPU，读/擦最多几百毫秒，不能霸占 */
        Delay_Ms(1u);
        elapsed++;
    }
    return 0;
}

uint32_t w25q_jedec_id(const struct device *dev)
{
    const struct w25q_config *cfg = (const struct w25q_config *)dev->config;
    uint8_t tx[4] = { W25Q_CMD_JEDEC_ID, 0xFFu, 0xFFu, 0xFFu };
    uint8_t rx[4] = { 0u, 0u, 0u, 0u };

    /* 用 transceive 而不是 read：一次事务里片选保持低，中间不能松开 */
    cs_low(cfg);
    (void)spi_transceive(cfg->spi, tx, rx, sizeof(tx));
    cs_high(cfg);

    return ((uint32_t)rx[1] << 16) | ((uint32_t)rx[2] << 8) | (uint32_t)rx[3];
}

int w25q_init(const struct device *dev)
{
    const struct w25q_config *cfg = (const struct w25q_config *)dev->config;
    struct w25q_data         *data = (struct w25q_data *)dev->data;
    uint32_t id;

    if ((cfg == NULL) || (data == NULL) || (cfg->spi == NULL) || (cfg->cs_gpio == NULL)) {
        return -1;
    }

    /* 片选是普通输出，初始化时先拉高（不选中） */
    (void)gpio_pin_configure(cfg->cs_gpio, cfg->cs_pin, GPIO_OUTPUT);
    cs_high(cfg);
    Delay_Ms(5u);

    id = w25q_jedec_id(dev);
    data->jedec_id = id;
    data->ready = 0u;

    if (id == 0u || id == 0xFFFFFFu) {
        Log_Printf("w25q: JEDEC ID 读到 0x%06lx（无响应，检查 SPI2 与 CS）\n",
                   (unsigned long)id);
        return -1;
    }

    Log_Printf("w25q: JEDEC ID 0x%06lx%s\n", (unsigned long)id,
               (id == cfg->jedec_id) ? "" : "（与期望值不同）");

    /* 上电可能停在一次未完成的操作上（例如刚断电），先等它闲 */
    if (w25q_wait_ready(dev, 500u) != 0) {
        Log_Printf("w25q: 芯片一直忙\n");
        return -1;
    }

    data->ready = 1u;
    return 0;
}

int w25q_read(const struct device *dev, uint32_t addr, uint8_t *buf, size_t len)
{
    const struct w25q_config *cfg = (const struct w25q_config *)dev->config;
    uint8_t cmd[4];

    if ((buf == NULL) || (len == 0u) || (addr + len > W25Q_SIZE)) {
        return -1;
    }

    cmd[0] = W25Q_CMD_READ_DATA;
    cmd[1] = (uint8_t)(addr >> 16);
    cmd[2] = (uint8_t)(addr >> 8);
    cmd[3] = (uint8_t)(addr);

    cs_low(cfg);
    if (spi_write(cfg->spi, cmd, sizeof(cmd)) != 0) {
        cs_high(cfg);
        return -1;
    }
    /* 读数据：发 0xFF 换回真实数据，片选全程保持低 */
    {
        uint8_t dummy[64];

        for (size_t sent = 0u; sent < len; ) {
            size_t n = len - sent;

            if (n > sizeof(dummy)) {
                n = sizeof(dummy);
            }
            for (size_t i = 0; i < n; i++) {
                dummy[i] = 0xFFu;
            }
            if (spi_transceive(cfg->spi, dummy, &buf[sent], n) != 0) {
                cs_high(cfg);
                return -1;
            }
            sent += n;
        }
    }
    cs_high(cfg);
    return 0;
}

int w25q_page_program(const struct device *dev, uint32_t addr, const uint8_t *buf, size_t len)
{
    const struct w25q_config *cfg = (const struct w25q_config *)dev->config;
    uint8_t cmd[4];

    if ((buf == NULL) || (len == 0u) || (len > W25Q_PAGE_SIZE) ||
        (addr % W25Q_PAGE_SIZE) + len > W25Q_PAGE_SIZE) {
        return -1;      /* 页编程不能跨页；调用者负责切页 */
    }

    w25q_write_enable(dev);

    cmd[0] = W25Q_CMD_PAGE_PROGRAM;
    cmd[1] = (uint8_t)(addr >> 16);
    cmd[2] = (uint8_t)(addr >> 8);
    cmd[3] = (uint8_t)(addr);

    cs_low(cfg);
    if ((spi_write(cfg->spi, cmd, sizeof(cmd)) != 0) ||
        (spi_write(cfg->spi, buf, len) != 0)) {
        cs_high(cfg);
        return -1;
    }
    cs_high(cfg);

    return w25q_wait_ready(dev, 50u);
}

int w25q_sector_erase(const struct device *dev, uint32_t addr)
{
    const struct w25q_config *cfg = (const struct w25q_config *)dev->config;
    uint8_t cmd[4];

    if (addr % W25Q_SECTOR_SIZE != 0u) {
        return -1;
    }

    w25q_write_enable(dev);

    cmd[0] = W25Q_CMD_SECTOR_ERASE;
    cmd[1] = (uint8_t)(addr >> 16);
    cmd[2] = (uint8_t)(addr >> 8);
    cmd[3] = (uint8_t)(addr);

    cs_low(cfg);
    (void)spi_write(cfg->spi, cmd, sizeof(cmd));
    cs_high(cfg);

    /* 4 KB 扇区擦除典型 45 ms，最坏 400 ms */
    return w25q_wait_ready(dev, 600u);
}
