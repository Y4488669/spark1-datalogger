/**
  ******************************************************************************
  * @file    devices.c
  * @brief   星火一号的硬件实例配置表
  *
  *          这个文件相当于 Zephyr 里由 devicetree 生成的那一层：把"板子上有什么"
  *          写成常量，驱动代码只解释它，不写死引脚。
  *
  *          改接线时只改这里（按键引脚另见 board/key.h，两者必须一致，见 DEV-09.3）。
  *
  *          名字用的是宏 DEVICE_DEFINE 的第一个参数，这个名字同时也是 C 标识符，
  *          所以其他文件要通过 device/devices.h 里的 extern 声明来用它。
  ******************************************************************************
  */

#include "stm32f4xx_hal.h"

#include "board/devices.h"

#include "device/device.h"
#include "device/gpio/gpio.h"
#include "device/led/led.h"
#include "device/gpio/gpio_stm32.h"   /* struct gpio_stm32_config + 驱动的 api/init */
#include "device/sensor/icm20608.h"   /* ICM-20608 六轴 IMU */
#include "device/sensor/ap3216c.h"   /* AP3216C 光照/接近 */
#include "device/sensor/aht21.h"     /* AHT21 温湿度 */
#include "device/display/st7789v.h"  /* LCD 驱动 */
#include "device/spi/spi_stm32.h"    /* SPI 驱动 */
#include "device/flash/w25q.h"       /* W25Q64 */
#include "board/lcd.h"               /* LCD 命令/数据窗基址 */
#include "device/led/led_gpio.h"     /* struct led_gpio_config   + 驱动的 api/init */
#include "device/i2c/i2c_gpio.h"     /* struct i2c_gpio_config   + 驱动的 api/init */

/* ---------------------------------------------------------------- GPIO 端口 */
/* 星火一号的 RGB LED 在 GPIOF，按键在 GPIOC（按键仍走 board/key.c） */
static const struct gpio_stm32_config gpiof_config = {
    .port    = GPIOF,
    .clk_bit = RCC_AHB1ENR_GPIOFEN,
};

static const struct gpio_stm32_config gpioc_config = {
    .port    = GPIOC,
    .clk_bit = RCC_AHB1ENR_GPIOCEN,
};

/* 优先级与 board/board.c 的优先级表一致：端口 20，用端口的 led 40。
 * 顺序由链接器按 (级别, 优先级) 排好，不靠这里的书写次序。 */
DEVICE_DEFINE(dev_gpiof, "GPIOF", gpio_stm32_init, NULL, &gpiof_config,
              PRE_KERNEL_1, 20, &gpio_stm32_api);

DEVICE_DEFINE(dev_gpioc, "GPIOC", gpio_stm32_init, NULL, &gpioc_config,
              PRE_KERNEL_1, 20, &gpio_stm32_api);

/* SPI2 的片选 PB12 走 gpio 子系统，所以 B 口也要注册一个设备 */
static const struct gpio_stm32_config gpiob_config = {
    .port    = GPIOB,
    .clk_bit = RCC_AHB1ENR_GPIOBEN,
};

DEVICE_DEFINE(dev_gpiob, "GPIOB", gpio_stm32_init, NULL, &gpiob_config,
              PRE_KERNEL_1, 20, &gpio_stm32_api);

/* 软 I²C 用的两个端口：I2C2 在 PF0/PF1，AHT21 专用的 I2C3 在 PE0/PE1 */
static const struct gpio_stm32_config gpioe_config = {
    .port    = GPIOE,
    .clk_bit = RCC_AHB1ENR_GPIOEEN,
};

DEVICE_DEFINE(dev_gpioe, "GPIOE", gpio_stm32_init, NULL, &gpioe_config,
              PRE_KERNEL_1, 20, &gpio_stm32_api);

/* ---------------------------------------------------------------- RGB LED */
/* 星火一号：共阳接法，低电平点亮；PF12 = 红，PF11 = 蓝 */
static const struct led_gpio_cfg_entry led_red_entries[] = {
    { .gpio = DEVICE_GET(dev_gpiof), .pin = (1u << 12), .active_low = true },
};

static const struct led_gpio_config led_red_config = {
    .num_leds = sizeof(led_red_entries) / sizeof(led_red_entries[0]),
    .leds     = led_red_entries,
};

static const struct led_gpio_cfg_entry led_blue_entries[] = {
    { .gpio = DEVICE_GET(dev_gpiof), .pin = (1u << 11), .active_low = true },
};

static const struct led_gpio_config led_blue_config = {
    .num_leds = sizeof(led_blue_entries) / sizeof(led_blue_entries[0]),
    .leds     = led_blue_entries,
};

DEVICE_DEFINE(dev_led_red, "LED_RED", led_gpio_init, NULL, &led_red_config,
              PRE_KERNEL_1, 40, &led_gpio_api);

DEVICE_DEFINE(dev_led_blue, "LED_BLUE", led_gpio_init, NULL, &led_blue_config,
              PRE_KERNEL_1, 40, &led_gpio_api);

/* ---------------------------------------------------------------- 软 I²C 总线 */
/* 半周期延时按 100 kHz 算：10 µs / 2 = 5000 ns。
 * 引脚极性无关，两根线都是开漏 + 上拉，由驱动配置。 */
#define I2C_HALF_PERIOD_NS(clock_hz)   (500000000u / (clock_hz))

static const struct i2c_gpio_config i2c2_config = {
    .base = { .clock_hz = 100000u },
    .gpio = DEVICE_GET(dev_gpiof),
    .scl  = (1u << 1),                  /* PF1 */
    .sda  = (1u << 0),                  /* PF0 */
    .half_period_ns = I2C_HALF_PERIOD_NS(100000u),
};

static const struct i2c_gpio_config i2c3_config = {
    .base = { .clock_hz = 100000u },
    .gpio = DEVICE_GET(dev_gpioe),
    .scl  = (1u << 0),                  /* PE0 */
    .sda  = (1u << 1),                  /* PE1 */
    .half_period_ns = I2C_HALF_PERIOD_NS(100000u),
};

/* I²C 设备排在端口（20）之后、LED（40）之前：它们依赖端口时钟 */
DEVICE_DEFINE(dev_i2c2, "I2C2", i2c_gpio_init, NULL, &i2c2_config,
              PRE_KERNEL_1, 30, &i2c_gpio_api);

DEVICE_DEFINE(dev_i2c3, "I2C3", i2c_gpio_init, NULL, &i2c3_config,
              PRE_KERNEL_1, 30, &i2c_gpio_api);

/* ---------------------------------------------------------------- 传感器 */
/* ICM-20608：I²C2 @0x68（AD0 接地）。加速度 4g、陀螺 500 dps、DLPF=3，
 * 与 Zephyr 侧 spark1 板级 DTS 的 accel-fs=4 / gyro-fs=500 / smplrt-div=0 一致。
 * 注册在 PRE_KERNEL_2：初始化只做 I²C 读写加 100 ms 复位等待，用 HAL_Delay
 * （SysTick 在 PRE_KERNEL_1 级已跑），不需要内核。放 POST_KERNEL 的话裸机自检固件
 * 就初始化不到它——Board_Init() 只跑到 PRE_KERNEL_2。 */
static const struct icm20608_config icm20608_config = {
    .i2c      = &dev_i2c2,
    .addr     = 0x68,
    .accel_fs = ICM20608_ACCEL_FS_4G,
    .gyro_fs  = ICM20608_GYRO_FS_500DPS,
    .dlpf_cfg = ICM20608_DLPF_CFG,
};

static struct icm20608_data icm20608_data;

DEVICE_DEFINE(dev_icm20608, "ICM20608", icm20608_init, &icm20608_data,
              &icm20608_config, PRE_KERNEL_2, 10, &icm20608_api);

/* AP3216C：I²C2 @0x1E（光照 / 红外 / 接近，轮询；中断脚 PG13 未用）。
 * 初始化要等 150 ms 让第一次 ALS 转换完成。 */
static const struct ap3216c_config ap3216c_config = {
    .i2c  = &dev_i2c2,
    .addr = 0x1E,
};

static struct ap3216c_data ap3216c_data;

DEVICE_DEFINE(dev_ap3216c, "AP3216C", ap3216c_init, &ap3216c_data,
              &ap3216c_config, PRE_KERNEL_2, 20, &ap3216c_api);

/* AHT21：I²C3 @0x38（温湿度）。初始化要读状态、必要时发初始化命令。 */
static const struct aht21_config aht21_config = {
    .i2c  = &dev_i2c3,
    .addr = 0x38,
};

static struct aht21_data aht21_data;

DEVICE_DEFINE(dev_aht21, "AHT21", aht21_init, &aht21_data,
              &aht21_config, PRE_KERNEL_2, 30, &aht21_api);

/* ---------------------------------------------------------------- 显示屏 */
/* ST7789V3 240×240，FSMC NE3 8 位 8080 总线（命令窗/数据窗差 0x40000）。
 * 板级的引脚、FSMC 与硬复位在 board/lcd.c（PRE_KERNEL_1/25），
 * 这里只做屏自己的初始化序列。 */
static const struct st7789v_config st7789v_config = {
    .base = {
        .cmd_addr  = LCD_CMD_ADDR,
        .data_addr = LCD_DATA_ADDR,
        .width     = LCD_WIDTH,
        .height    = LCD_HEIGHT,
        .x_offset  = 0,
        .y_offset  = 0,
    },
    .ready_ms = 120u,
};

static struct st7789v_data st7789v_data;

DEVICE_DEFINE(dev_lcd, "LCD", st7789v_init, &st7789v_data, &st7789v_config,
              PRE_KERNEL_2, 40, &st7789v_api);

/* ---------------------------------------------------------------- SPI 与 SPI Flash */
/* SPI2：SCK=PB13、MISO=PC2、MOSI=PC3（全部 AF5），CS=PB12 用普通 GPIO。
 * 引脚配置放在这里，因为"哪个脚是片选"属于板级知识；驱动只管拉那个脚。 */
static int board_spi2_pins_init(void)
{
    GPIO_InitTypeDef gpio = { 0 };

    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();

    /* SCK / MISO / MOSI：AF5，高速 */
    gpio.Mode      = GPIO_MODE_AF_PP;
    gpio.Pull      = GPIO_NOPULL;
    gpio.Speed     = GPIO_SPEED_FREQ_VERY_HIGH;
    gpio.Alternate = GPIO_AF5_SPI2;

    gpio.Pin = GPIO_PIN_13;                 /* PB13 SCK */
    HAL_GPIO_Init(GPIOB, &gpio);
    gpio.Pin = GPIO_PIN_2 | GPIO_PIN_3;     /* PC2 MISO / PC3 MOSI */
    HAL_GPIO_Init(GPIOC, &gpio);

    /* CS：PB12 普通推挽输出，上电先拉高 */
    gpio.Mode      = GPIO_MODE_OUTPUT_PP;
    gpio.Speed     = GPIO_SPEED_FREQ_HIGH;
    gpio.Alternate = 0;
    gpio.Pin       = GPIO_PIN_12;
    HAL_GPIO_Init(GPIOB, &gpio);
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_12, GPIO_PIN_SET);
    return 0;
}


static const struct spi_stm32_config spi2_config = {
    .base = {
        .clock_hz = 10000000u,              /* 10 MHz：一页 256 B 约 200 µs */
    },
    .instance = SPI2,
    .clk_bit  = RCC_APB1ENR_SPI2EN,
};

DEVICE_DEFINE(dev_spi2, "SPI2", spi_stm32_init, NULL, &spi2_config,
              PRE_KERNEL_2, 10, &spi_stm32_api);

static const struct w25q_config w25q_config = {
    .spi      = &dev_spi2,
    .cs_gpio  = &dev_gpiob,
    .cs_pin   = (1u << 12),
    .jedec_id = W25Q_JEDEC_W25Q64,
};

static struct w25q_data w25q_data;

DEVICE_DEFINE(dev_w25q, "W25Q64", w25q_init, &w25q_data, &w25q_config,
              PRE_KERNEL_2, 20, NULL);

/* ---------------------------------------------------------------- 注册 */
/* 本文件的非设备条目（设备条目见各自的 DEVICE_DEFINE：它们必须贴着对应的
 * config 与实例结构体，不能搬到文件末尾，否则要前置声明一堆结构体）。 */
SYS_INIT(board_spi2_pins_init, PRE_KERNEL_1, 22);
