/**
  ******************************************************************************
  * @file    icm20608.c
  * @brief   ICM-20608 驱动：sensor 子系统 v1 适配
  *
  *          输出单位跟 Zephyr 一致：加速度 m/s²、角速度 rad/s、模温 °C。
  *          记录格式要的"毫重力 / 0.1 度每秒"由 sensor.c 里的整数换算负责，
  *          驱动不重复做这件事。
  ******************************************************************************
  */

#include "stm32f4xx_hal.h"

#include "device/sensor/icm20608.h"

#include "board/delay.h"                /* Delay_Ms：等器件复位/稳定 */
#include "board/uart.h"                 /* Log_Printf，仅排障用 */

/* ---------------------------------------------------------------- 灵敏度 */
/* 见 datasheet 的 "Sensitivity Scale Factor" 表 */
#define ICM20608_LSB_PER_G_2G      16384.0f
#define ICM20608_LSB_PER_G_4G       8192.0f
#define ICM20608_LSB_PER_G_8G       4096.0f
#define ICM20608_LSB_PER_G_16G      2048.0f

#define ICM20608_LSB_PER_DPS_250     131.0f
#define ICM20608_LSB_PER_DPS_500      65.5f
#define ICM20608_LSB_PER_DPS_1000     32.8f
#define ICM20608_LSB_PER_DPS_2000     16.4f

#define ICM20608_LSB_PER_CELSIUS     326.8f
#define ICM20608_TEMP_OFFSET_C        25.0f

#define ICM20608_G_TO_MS2            9.80665f
#define ICM20608_DEG_TO_RAD          0.017453292519943295f

/* 复位后要等内部振荡器稳定；Delay_Ms() 现在是 HAL_Delay（SysTick 已在跑） */
#define ICM20608_RESET_DELAY_MS      100u
#define ICM20608_SETTLE_DELAY_MS     10u

/* ---------------------------------------------------------------- 小工具 */

static int16_t be16(const uint8_t *p)
{
    return (int16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

/** @brief 把 float 写进 sensor_value（val1 整数、val2 百万分之一，同号） */
static void put_value(struct sensor_value *val, float v)
{
    int32_t ipart = (int32_t)v;
    val->val1 = ipart;
    val->val2 = (int32_t)((v - (float)ipart) * 1000000.0f);
}

static float accel_scale(uint8_t fs)
{
    switch (fs) {
    case ICM20608_ACCEL_FS_2G:  return ICM20608_G_TO_MS2 / ICM20608_LSB_PER_G_2G;
    case ICM20608_ACCEL_FS_8G:  return ICM20608_G_TO_MS2 / ICM20608_LSB_PER_G_8G;
    case ICM20608_ACCEL_FS_16G: return ICM20608_G_TO_MS2 / ICM20608_LSB_PER_G_16G;
    case ICM20608_ACCEL_FS_4G:
    default:                    return ICM20608_G_TO_MS2 / ICM20608_LSB_PER_G_4G;
    }
}

static float gyro_scale(uint8_t fs)
{
    switch (fs) {
    case ICM20608_GYRO_FS_250DPS:  return ICM20608_DEG_TO_RAD / ICM20608_LSB_PER_DPS_250;
    case ICM20608_GYRO_FS_1000DPS: return ICM20608_DEG_TO_RAD / ICM20608_LSB_PER_DPS_1000;
    case ICM20608_GYRO_FS_2000DPS: return ICM20608_DEG_TO_RAD / ICM20608_LSB_PER_DPS_2000;
    case ICM20608_GYRO_FS_500DPS:
    default:                       return ICM20608_DEG_TO_RAD / ICM20608_LSB_PER_DPS_500;
    }
}

/* ---------------------------------------------------------------- 初始化 */

int icm20608_init(const struct device *dev)
{
    const struct icm20608_config *cfg  = (const struct icm20608_config *)dev->config;
    struct icm20608_data         *data = (struct icm20608_data *)dev->data;
    uint8_t whoami = 0u;
    int err;

    if ((cfg == NULL) || (data == NULL) || (cfg->i2c == NULL)) {
        return -1;
    }

    data->accel_per_lsb = accel_scale(cfg->accel_fs);
    data->gyro_per_lsb  = gyro_scale(cfg->gyro_fs);
    data->whoami        = 0u;

    /* 1. 读身份：不匹配只记录，不当失败（兼容替代片，与 Zephyr 侧一致） */
    err = i2c_reg_read_byte(cfg->i2c, cfg->addr, ICM20608_REG_WHO_AM_I, &whoami);
    if (err != 0) {
        Log_Printf("icm20608: WHO_AM_I 读失败 (%d)\n", err);
        return err;
    }
    data->whoami = whoami;
    Log_Printf("icm20608: WHO_AM_I 0x%02x (datasheet 0xae)\n", (unsigned)whoami);

    /* 2. 软复位 */
    err = i2c_reg_write_byte(cfg->i2c, cfg->addr, ICM20608_REG_PWR_MGMT_1,
                             ICM20608_PWR_DEVICE_RESET);
    if (err != 0) {
        return err;
    }
    Delay_Ms(ICM20608_RESET_DELAY_MS);

    /* 3. 时钟源 + 低通 + 两个量程（smplrt_div = 0 即最高输出率） */
    err = i2c_reg_write_byte(cfg->i2c, cfg->addr, ICM20608_REG_PWR_MGMT_1,
                             ICM20608_PWR_CLK_PLL);
    if (err == 0) {
        err = i2c_reg_write_byte(cfg->i2c, cfg->addr, ICM20608_REG_CONFIG,
                                 cfg->dlpf_cfg);
    }
    if (err == 0) {
        err = i2c_reg_write_byte(cfg->i2c, cfg->addr, ICM20608_REG_GYRO_CONFIG,
                                 cfg->gyro_fs);
    }
    if (err == 0) {
        err = i2c_reg_write_byte(cfg->i2c, cfg->addr, ICM20608_REG_ACCEL_CONFIG,
                                 cfg->accel_fs);
    }
    if (err != 0) {
        Log_Printf("icm20608: 配置失败 (%d)\n", err);
        return err;
    }

    Delay_Ms(ICM20608_SETTLE_DELAY_MS);
    return 0;
}

/* ---------------------------------------------------------------- sensor v1 */

/** @brief 触发一次转换并把 14 字节突发读的结果存进 data */
static int icm20608_sample_fetch(const struct device *dev, enum sensor_channel chan)
{
    const struct icm20608_config *cfg  = (const struct icm20608_config *)dev->config;
    struct icm20608_data         *data = (struct icm20608_data *)dev->data;
    uint8_t buf[ICM20608_DATA_LEN];
    int err;

    (void)chan;             /* 这颗芯片一次突发读就拿到全部通道，不做区分 */

    err = i2c_burst_read(cfg->i2c, cfg->addr, ICM20608_REG_ACCEL_XOUT_H,
                         buf, sizeof(buf));
    if (err != 0) {
        return err;
    }

    data->accel_raw[0] = be16(&buf[0]);
    data->accel_raw[1] = be16(&buf[2]);
    data->accel_raw[2] = be16(&buf[4]);
    data->temp_raw     = be16(&buf[6]);
    data->gyro_raw[0]  = be16(&buf[8]);
    data->gyro_raw[1]  = be16(&buf[10]);
    data->gyro_raw[2]  = be16(&buf[12]);
    return 0;
}

/** @brief 把内部原始值换算成物理量写进 val（多轴通道按 X/Y/Z 顺序写 val[0..2]） */
static int icm20608_channel_get(const struct device *dev, enum sensor_channel chan,
                                struct sensor_value *val)
{
    struct icm20608_data *data = (struct icm20608_data *)dev->data;
    uint8_t i;

    if (val == NULL) {
        return -1;
    }

    switch (chan) {
    case SENSOR_CHAN_ACCEL_X:
    case SENSOR_CHAN_ACCEL_Y:
    case SENSOR_CHAN_ACCEL_Z:
    case SENSOR_CHAN_ACCEL_XYZ:
        for (i = 0u; i < 3u; i++) {
            put_value(&val[i], (float)data->accel_raw[i] * data->accel_per_lsb);
        }
        if (chan != SENSOR_CHAN_ACCEL_XYZ) {
            val[0] = val[chan - SENSOR_CHAN_ACCEL_X];
        }
        return 0;

    case SENSOR_CHAN_GYRO_X:
    case SENSOR_CHAN_GYRO_Y:
    case SENSOR_CHAN_GYRO_Z:
    case SENSOR_CHAN_GYRO_XYZ:
        for (i = 0u; i < 3u; i++) {
            put_value(&val[i], (float)data->gyro_raw[i] * data->gyro_per_lsb);
        }
        if (chan != SENSOR_CHAN_GYRO_XYZ) {
            val[0] = val[chan - SENSOR_CHAN_GYRO_X];
        }
        return 0;

    case SENSOR_CHAN_DIE_TEMP:
    case SENSOR_CHAN_ALL:
        put_value(&val[0], (float)data->temp_raw / ICM20608_LSB_PER_CELSIUS
                           + ICM20608_TEMP_OFFSET_C);
        return 0;

    default:
        return -1;      /* 这颗芯片没有光照/湿度/接近通道 */
    }
}

const struct sensor_driver_api icm20608_api = {
    .sample_fetch = icm20608_sample_fetch,
    .channel_get  = icm20608_channel_get,
};
