/**
  ******************************************************************************
  * @file    ap3216c.c
  * @brief   AP3216C 驱动：sensor 子系统 v1 适配
  *
  *          输出说明（**还没做光照标定，所以是原始计数而不是 lux**）：
  *            SENSOR_CHAN_LIGHT  → ALS 原始计数（val1）
  *            SENSOR_CHAN_PROX   → PS 接近量（val1，已去掉 bit15 的物体检测标志）
  *            SENSOR_CHAN_IR     → IR 原始计数（val1）
  *            SENSOR_CHAN_ALL    → 三个都写，val[0]=LIGHT、val[1]=PROX、val[2]=IR
  *
  *          记录格式里 als/ir/prox 本来就是 uint16 原始值（Zephyr 侧 dl_sensors.c
  *          也是 `(uint16_t)als.val1` 这样取），所以这里不做 lux 换算。
  ******************************************************************************
  */

#include "device/sensor/ap3216c.h"

#include "board/delay.h"
#include "board/uart.h"

/**
  * @brief 逐寄存器读 0x0A..0x0F
  * @note  不用 i2c_burst_read：这颗片的自动递增突发读会返回全 0 或重复同一个字，
  *        原因与证据见 ap3216c.h 的说明。
  */
static int ap3216c_read_regs(const struct device *dev, uint8_t *buf)
{
    const struct ap3216c_config *cfg = (const struct ap3216c_config *)dev->config;
    int err;

    for (uint8_t i = 0u; i < AP3216C_DATA_REGS; i++) {
        err = i2c_reg_read_byte(cfg->i2c, cfg->addr, (uint8_t)(AP3216C_REG_IR_L + i),
                                &buf[i]);
        if (err != 0) {
            return err;
        }
    }
    return 0;
}

/* 16 位字是低字节在前（与 ICM-20608 的大端相反） */
static uint16_t le16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[1] << 8) | (uint16_t)p[0]);
}

int ap3216c_init(const struct device *dev)
{
    const struct ap3216c_config *cfg  = (const struct ap3216c_config *)dev->config;
    struct ap3216c_data         *data = (struct ap3216c_data *)dev->data;
    uint8_t mode = 0u;
    int err;

    if ((cfg == NULL) || (data == NULL) || (cfg->i2c == NULL)) {
        return -1;
    }

    /* 按 datasheet 的上电顺序来，不直接改模式位：热复位后器件状态未定义 */
    err = i2c_reg_write_byte(cfg->i2c, cfg->addr, AP3216C_REG_SYSTEM, AP3216C_SOFT_RESET);
    if (err != 0) {
        Log_Printf("ap3216c: 软复位失败 (%d)\n", err);
        return err;
    }
    Delay_Ms(AP3216C_RESET_DELAY_MS);

    err = i2c_reg_write_byte(cfg->i2c, cfg->addr, AP3216C_REG_INT_CLEAR,
                            AP3216C_INT_CLEAR_MODE);
    if (err == 0) {
        err = i2c_reg_write_byte(cfg->i2c, cfg->addr, AP3216C_REG_SYSTEM,
                                 AP3216C_MODE_ALS_PS_IR);
    }
    if (err != 0) {
        Log_Printf("ap3216c: 配置失败 (%d)\n", err);
        return err;
    }

    Delay_Ms(AP3216C_SETTLE_MS);

    err = i2c_reg_read_byte(cfg->i2c, cfg->addr, AP3216C_REG_SYSTEM, &mode);
    if (err != 0) {
        return err;
    }
    data->mode = mode;
    if (mode != AP3216C_MODE_ALS_PS_IR) {
        Log_Printf("ap3216c: 模式读回 0x%02x，期望 0x%02x\n",
                   (unsigned)mode, (unsigned)AP3216C_MODE_ALS_PS_IR);
        return -1;
    }
    return 0;
}

static int ap3216c_sample_fetch(const struct device *dev, enum sensor_channel chan)
{
    struct ap3216c_data *data = (struct ap3216c_data *)dev->data;
    uint8_t buf[AP3216C_DATA_REGS];
    uint16_t ps_raw;
    int err;

    (void)chan;                 /* 一次读回三个通道，不做区分 */

    err = ap3216c_read_regs(dev, buf);
    if (err != 0) {
        return err;
    }

    data->ir   = le16(&buf[0]);
    data->als  = le16(&buf[2]);
    ps_raw     = le16(&buf[4]);
    data->prox = (uint16_t)(ps_raw & AP3216C_PS_DATA_MASK);
    data->object_near = ((ps_raw & AP3216C_PS_OBJECT) != 0u) ? 1u : 0u;
    return 0;
}

static int ap3216c_channel_get(const struct device *dev, enum sensor_channel chan,
                               struct sensor_value *val)
{
    struct ap3216c_data *data = (struct ap3216c_data *)dev->data;

    if (val == NULL) {
        return -1;
    }

    switch (chan) {
    case SENSOR_CHAN_LIGHT:
        val[0].val1 = (int32_t)data->als;
        val[0].val2 = 0;
        return 0;
    case SENSOR_CHAN_PROX:
        val[0].val1 = (int32_t)data->prox;
        val[0].val2 = 0;
        return 0;
    case SENSOR_CHAN_IR:
        val[0].val1 = (int32_t)data->ir;
        val[0].val2 = 0;
        return 0;
    case SENSOR_CHAN_ALL:
        val[0].val1 = (int32_t)data->als;   val[0].val2 = 0;
        val[1].val1 = (int32_t)data->prox;  val[1].val2 = 0;
        val[2].val1 = (int32_t)data->ir;    val[2].val2 = 0;
        return 0;
    default:
        return -1;              /* 这颗片没有加速度/温湿度通道 */
    }
}

const struct sensor_driver_api ap3216c_api = {
    .sample_fetch = ap3216c_sample_fetch,
    .channel_get  = ap3216c_channel_get,
};
