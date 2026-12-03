/**
  ******************************************************************************
  * @file    aht21.c
  * @brief   AHT21 驱动：sensor 子系统 v1 适配
  *
  *          输出单位：SENSOR_CHAN_AMBIENT_TEMP 为 °C，SENSOR_CHAN_HUMIDITY 为 %。
  *          内部一律用整数：温度的千分之一度、湿度的百万分之一（ppm）各存一份，
  *          channel_get 只做拆分，不引入 float（这颗片的精度本来就不需要）。
  ******************************************************************************
  */

#include "device/sensor/aht21.h"

#include "board/delay.h"
#include "board/uart.h"

/* 20 位原始值的满量程 */
#define AHT21_RAW_FULL_SCALE  1048576LL     /* 1 << 20 */

/* 读状态：先写命令字节，再单独读一个字节 */
static int aht21_status(const struct device *dev, uint8_t *status)
{
    const struct aht21_config *cfg = (const struct aht21_config *)dev->config;
    uint8_t cmd = AHT21_CMD_STATUS;
    int err;

    err = i2c_write(cfg->i2c, cfg->addr, &cmd, 1u);
    if (err != 0) {
        return err;
    }
    return i2c_read(cfg->i2c, cfg->addr, status, 1u);
}

/* 三字节命令 */
static int aht21_write3(const struct device *dev, uint8_t a, uint8_t b, uint8_t c)
{
    const struct aht21_config *cfg = (const struct aht21_config *)dev->config;
    uint8_t buf[3] = { a, b, c };

    return i2c_write(cfg->i2c, cfg->addr, buf, sizeof(buf));
}

int aht21_init(const struct device *dev)
{
    const struct aht21_config *cfg  = (const struct aht21_config *)dev->config;
    struct aht21_data         *data = (struct aht21_data *)dev->data;
    uint8_t status = 0u;
    int err;

    if ((cfg == NULL) || (data == NULL) || (cfg->i2c == NULL)) {
        return -1;
    }

    err = aht21_status(dev, &status);
    if (err != 0) {
        Log_Printf("aht21: 状态读取失败 (%d)\n", err);
        return err;
    }
    Log_Printf("aht21: 上电状态 0x%02x\n", (unsigned)status);

    /* 标定位没置上 → 走 AHT20/AHT21 的初始化命令 */
    if ((status & AHT21_STATUS_CAL) != AHT21_STATUS_CAL) {
        err = aht21_write3(dev, AHT21_CMD_INIT, 0x08u, 0x00u);
        if (err != 0) {
            return err;
        }
        Delay_Ms(AHT21_INIT_DELAY_MS);
        err = aht21_status(dev, &status);
        if (err != 0) {
            return err;
        }
        Log_Printf("aht21: 0xBE 初始化后状态 0x%02x\n", (unsigned)status);
    }

    /* 有些批次只认 AHT10 的 0xE1 */
    if ((status & AHT21_STATUS_CAL) != AHT21_STATUS_CAL) {
        Log_Printf("aht21: 标定位仍为 0 (0x%02x)，改试 AHT10 的 0xE1\n", (unsigned)status);
        err = aht21_write3(dev, AHT21_CMD_INIT_AHT10, 0x08u, 0x00u);
        if (err != 0) {
            return err;
        }
        Delay_Ms(AHT21_INIT_DELAY_MS);
        (void)aht21_status(dev, &status);
        Log_Printf("aht21: 0xE1 初始化后状态 0x%02x\n", (unsigned)status);
    }

    data->status = status;
    data->cal_ok = ((status & AHT21_STATUS_CAL) == AHT21_STATUS_CAL) ? 1u : 0u;
    return (data->cal_ok != 0u) ? 0 : -1;
}

static int aht21_sample_fetch(const struct device *dev, enum sensor_channel chan)
{
    const struct aht21_config *cfg  = (const struct aht21_config *)dev->config;
    struct aht21_data         *data = (struct aht21_data *)dev->data;
    uint8_t buf[AHT21_MEASURE_LEN];
    uint32_t raw_hum;
    uint32_t raw_temp;
    int err;

    (void)chan;                 /* 一次转换同时给出温度与湿度 */

    err = aht21_write3(dev, AHT21_CMD_TRIGGER, 0x33u, 0x00u);
    if (err != 0) {
        return err;
    }
    Delay_Ms(AHT21_MEASURE_DELAY_MS);

    err = i2c_read(cfg->i2c, cfg->addr, buf, sizeof(buf));
    if (err != 0) {
        return err;
    }

    if ((buf[0] & AHT21_STATUS_BUSY) != 0u) {
        Delay_Ms(AHT21_RETRY_DELAY_MS);
        err = i2c_read(cfg->i2c, cfg->addr, buf, sizeof(buf));
        if (err != 0) {
            return err;
        }
        if ((buf[0] & AHT21_STATUS_BUSY) != 0u) {
            return -1;      /* 还是忙：这一帧放弃，调用者按失败计数 */
        }
    }

    data->status = buf[0];

    /* 湿度 20 位：buf[1] buf[2] + buf[3] 高 4 位 */
    raw_hum  = ((uint32_t)buf[1] << 12) | ((uint32_t)buf[2] << 4) | ((uint32_t)buf[3] >> 4);
    /* 温度 20 位：buf[3] 低 4 位 + buf[4] buf[5] */
    raw_temp = (((uint32_t)buf[3] & 0x0Fu) << 16) | ((uint32_t)buf[4] << 8) | (uint32_t)buf[5];

    /* 湿度 0..100 %RH → 百万分之一（100 % = 100e6） */
    data->hum_mppm = (int32_t)(((int64_t)raw_hum * 100000000LL) / AHT21_RAW_FULL_SCALE);
    /* 温度 -50..150 °C → 毫摄氏度 */
    data->temp_mc = (int32_t)(((int64_t)raw_temp * 200000LL) / AHT21_RAW_FULL_SCALE) - 50000;
    return 0;
}

static int aht21_channel_get(const struct device *dev, enum sensor_channel chan,
                             struct sensor_value *val)
{
    struct aht21_data *data = (struct aht21_data *)dev->data;

    if (val == NULL) {
        return -1;
    }

    switch (chan) {
    case SENSOR_CHAN_AMBIENT_TEMP:
    case SENSOR_CHAN_ALL:
        /* 毫摄氏度 → val1 整数度 + val2 百万分之一（同号，与 Zephyr 一致） */
        val[0].val1 = data->temp_mc / 1000;
        val[0].val2 = (data->temp_mc % 1000) * 1000;
        return 0;
    case SENSOR_CHAN_HUMIDITY:
        val[0].val1 = data->hum_mppm / 1000000;
        val[0].val2 = data->hum_mppm % 1000000;
        return 0;
    default:
        return -1;              /* 这颗片只有温湿度 */
    }
}

const struct sensor_driver_api aht21_api = {
    .sample_fetch = aht21_sample_fetch,
    .channel_get  = aht21_channel_get,
};
