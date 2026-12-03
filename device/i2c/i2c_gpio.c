/**
  ******************************************************************************
  * @file    i2c_gpio.c
  * @brief   软件（位翻转）I²C 驱动
  *
  *          时序实现要点：
  *            - 两根线都配置成开漏输出（GPIO_MODE_OUTPUT_OD）+ 内部上拉，
  *              写 1 等于释放总线，写 0 等于拉低；读回用 gpio_pin_get 看实际电平，
  *              这样才能检测从机的 ACK。
  *            - 半周期延时用 DWT 周期计数器忙等，不用 OSTimeDly：
  *              I²C 事务期间绝不能被调度器切走，否则从机会看到超长时钟。
  *            - 没有"重复起始"通路：写寄存器号 + 读数据用两次事务（STOP 后重新 START），
  *              ICM-20608 / AP3216C / AHT21 都接受这种形式。
  ******************************************************************************
  */

#include "stm32f4xx_hal.h"

#include "device/i2c/i2c_gpio.h"

/* ---------------------------------------------------------------- DWT 延时 */

static uint32_t s_cycles_per_ns_num;    /* 每 ns 的周期数 × 1000，避免浮点 */
static int      s_dwt_ready;

static void dwt_delay_init(void)
{
    if (s_dwt_ready) {
        return;
    }
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0u;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

    /* SystemCoreClock 单位 Hz = 周期/秒；每 ns 的周期数 = SystemCoreClock / 1e9。
     * 为了避免浮点，存成 (周期数 × 1000) / ns 的整数形式。 */
    s_cycles_per_ns_num = (uint32_t)(SystemCoreClock / 1000000u);   /* 周期/µs */
    s_dwt_ready = 1;
}

/** @brief 忙等 ns 纳秒（用 DWT 周期计数器，误差几个周期） */
static void dwt_delay_ns(uint32_t ns)
{
    uint32_t cycles = (ns * s_cycles_per_ns_num) / 1000u;

    if (cycles == 0u) {
        cycles = 1u;
    }

    uint32_t start = DWT->CYCCNT;

    while ((DWT->CYCCNT - start) < cycles) {
        /* busy wait */
    }
}

/* ---------------------------------------------------------------- 线操作 */

static inline void scl_low(const struct i2c_gpio_config *cfg)  { (void)gpio_pin_set(cfg->gpio, cfg->scl, 0); }
static inline void scl_high(const struct i2c_gpio_config *cfg) { (void)gpio_pin_set(cfg->gpio, cfg->scl, 1); }
static inline void sda_low(const struct i2c_gpio_config *cfg)  { (void)gpio_pin_set(cfg->gpio, cfg->sda, 0); }
static inline void sda_high(const struct i2c_gpio_config *cfg) { (void)gpio_pin_set(cfg->gpio, cfg->sda, 1); }

static inline int sda_read(const struct i2c_gpio_config *cfg)
{
    return gpio_pin_get(cfg->gpio, cfg->sda);
}

static inline void half_delay(const struct i2c_gpio_config *cfg)
{
    dwt_delay_ns(cfg->half_period_ns);
}

/* ---------------------------------------------------------------- 基本时序 */

static void i2c_start(const struct i2c_gpio_config *cfg)
{
    sda_high(cfg);
    scl_high(cfg);
    half_delay(cfg);
    sda_low(cfg);           /* SCL 高时 SDA 下降 = START */
    half_delay(cfg);
    scl_low(cfg);
    half_delay(cfg);
}

static void i2c_stop(const struct i2c_gpio_config *cfg)
{
    scl_low(cfg);
    sda_low(cfg);
    half_delay(cfg);
    scl_high(cfg);
    half_delay(cfg);
    sda_high(cfg);          /* SCL 高时 SDA 上升 = STOP */
    half_delay(cfg);
}

/** @brief 写 1 字节，返回从机 ACK（0 = 有应答） */
static int i2c_write_byte(const struct i2c_gpio_config *cfg, uint8_t byte)
{
    for (int i = 7; i >= 0; i--) {
        if ((byte >> i) & 1u) {
            sda_high(cfg);
        } else {
            sda_low(cfg);
        }
        half_delay(cfg);
        scl_high(cfg);
        half_delay(cfg);
        scl_low(cfg);
        half_delay(cfg);
    }

    /* 第 9 个时钟：释放 SDA，读从机是否拉低 */
    sda_high(cfg);
    half_delay(cfg);
    scl_high(cfg);
    half_delay(cfg);

    int ack = (sda_read(cfg) == 0) ? 0 : -EIO;

    scl_low(cfg);
    half_delay(cfg);
    return ack;
}

/** @brief 读 1 字节，ack=0 表示回 ACK（还要继续读），ack!=0 表示 NACK（最后一字节） */
static uint8_t i2c_read_byte(const struct i2c_gpio_config *cfg, int send_ack)
{
    uint8_t byte = 0u;

    sda_high(cfg);                  /* 释放 SDA，交给从机驱动 */
    for (int i = 7; i >= 0; i--) {
        half_delay(cfg);
        scl_high(cfg);
        half_delay(cfg);
        if (sda_read(cfg) != 0) {
            byte |= (uint8_t)(1u << i);
        }
        scl_low(cfg);
    }

    /* 第 9 个时钟：主机回 ACK/NACK */
    if (send_ack == 0) {
        sda_low(cfg);
    } else {
        sda_high(cfg);
    }
    half_delay(cfg);
    scl_high(cfg);
    half_delay(cfg);
    scl_low(cfg);
    sda_high(cfg);                  /* 交还总线 */
    half_delay(cfg);
    return byte;
}

/* ---------------------------------------------------------------- 驱动实现 */

static int i2c_gpio_write(const struct device *dev, i2c_addr_t addr,
                          const uint8_t *buf, size_t len)
{
    const struct i2c_gpio_config *cfg = (const struct i2c_gpio_config *)dev->config;
    int rc = 0;

    if (cfg == NULL) {
        return -EINVAL;
    }

    i2c_start(cfg);
    rc = i2c_write_byte(cfg, (uint8_t)(addr << 1));          /* 写方向 */
    if (rc != 0) {
        i2c_stop(cfg);
        return -EIO;                                        /* 器件没应答（扫描时属正常） */
    }
    for (size_t i = 0u; i < len; i++) {
        rc = i2c_write_byte(cfg, buf[i]);
        if (rc != 0) {
            i2c_stop(cfg);
            return -EIO;
        }
    }
    i2c_stop(cfg);
    return 0;
}

static int i2c_gpio_read(const struct device *dev, i2c_addr_t addr,
                         uint8_t *buf, size_t len)
{
    const struct i2c_gpio_config *cfg = (const struct i2c_gpio_config *)dev->config;

    if (cfg == NULL || len == 0u) {
        return -EINVAL;
    }

    i2c_start(cfg);
    if (i2c_write_byte(cfg, (uint8_t)((addr << 1) | 1u)) != 0) {   /* 读方向 */
        i2c_stop(cfg);
        return -EIO;
    }
    for (size_t i = 0u; i < len; i++) {
        buf[i] = i2c_read_byte(cfg, (i + 1u == len) ? 1 : 0);      /* 最后一字节回 NACK */
    }
    i2c_stop(cfg);
    return 0;
}

int i2c_gpio_init(const struct device *dev)
{
    const struct i2c_gpio_config *cfg = (const struct i2c_gpio_config *)dev->config;
    int rc;

    if (cfg == NULL || cfg->gpio == NULL) {
        return -EINVAL;
    }

    dwt_delay_init();

    /* 开漏 + 上拉：写 1 = 释放总线 */
    rc = gpio_pin_configure(cfg->gpio, cfg->scl, GPIO_OUTPUT | GPIO_OPEN_DRAIN | GPIO_PULL_UP);
    if (rc != 0) {
        return rc;
    }
    rc = gpio_pin_configure(cfg->gpio, cfg->sda, GPIO_OUTPUT | GPIO_OPEN_DRAIN | GPIO_PULL_UP);
    if (rc != 0) {
        return rc;
    }

    sda_high(cfg);
    scl_high(cfg);
    return 0;
}

const struct i2c_driver_api i2c_gpio_api = {
    .write = i2c_gpio_write,
    .read  = i2c_gpio_read,
};
