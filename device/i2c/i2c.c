/**
  ******************************************************************************
  * @file    i2c.h 之上的通用事务实现
  * @brief   i2c_reg_* / i2c_burst_read / i2c_probe / i2c_scan
  *
  *          这些只用 write/read 两个原语拼出来，所以任何 i2c 驱动都能用。
  *          软件 I²C 驱动没有"重复起始"通路，所以"写完寄存器号再读"用
  *          write + read 两次事务实现——绝大多数传感器（ICM-20608、AP3216C、
  *          AHT21 的读命令）都接受这种形式。
  ******************************************************************************
  */

#include <string.h>

#include "device/i2c/i2c.h"

int i2c_reg_write_byte(const struct device *dev, i2c_addr_t addr,
                       uint8_t reg, uint8_t value)
{
    uint8_t buf[2];

    buf[0] = reg;
    buf[1] = value;
    return i2c_write(dev, addr, buf, sizeof(buf));
}

int i2c_reg_read_byte(const struct device *dev, i2c_addr_t addr,
                      uint8_t reg, uint8_t *value)
{
    int rc;

    if (value == NULL) {
        return -EINVAL;
    }
    rc = i2c_write(dev, addr, &reg, 1u);
    if (rc != 0) {
        return rc;
    }
    return i2c_read(dev, addr, value, 1u);
}

int i2c_burst_read(const struct device *dev, i2c_addr_t addr,
                   uint8_t reg, uint8_t *buf, size_t len)
{
    int rc;

    if (buf == NULL || len == 0u) {
        return -EINVAL;
    }
    rc = i2c_write(dev, addr, &reg, 1u);
    if (rc != 0) {
        return rc;
    }
    return i2c_read(dev, addr, buf, len);
}

int i2c_probe(const struct device *dev, i2c_addr_t addr)
{
    uint8_t dummy = 0u;

    /* 地址阶段有应答即视为存在；读 0 字节的实现在驱动里会返回 -EINVAL，
     * 所以统一读 1 字节，靠错误码区分"无应答"和"可读"。 */
    if (i2c_read(dev, addr, &dummy, 1u) == 0) {
        return 0;
    }
    /* 有些器件不接受直接读（例如 AHT21 需要先写触发命令），
     * 这时用 0 字节写探活：只发地址 + 写位。 */
    if (i2c_write(dev, addr, &dummy, 0u) == 0) {
        return 0;
    }
    return -EIO;
}

size_t i2c_scan(const struct device *dev, uint8_t *found, size_t max)
{
    size_t n = 0u;

    if (found == NULL || max == 0u) {
        return 0u;
    }
    /* 7 位地址 0x08..0x77 是常规可用区；0x00-0x07 与 0x78-0x7F 保留 */
    for (uint8_t addr = 0x08u; addr <= 0x77u; addr++) {
        if (i2c_probe(dev, addr) == 0) {
            found[n++] = addr;
            if (n >= max) {
                break;
            }
        }
    }
    return n;
}
