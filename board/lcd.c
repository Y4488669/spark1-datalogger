/**
  ******************************************************************************
  * @file    lcd.c
  * @brief   ST7789V3 屏的板级初始化（引脚 + FSMC + 复位 + 背光）
  *
  *          FSMC 配置用 HAL 的 SRAM 模式（MODE A）：
  *            - 8 位数据总线，SRAM 类型，写使能
  *            - 地址建立/数据建立时间按 Zephyr 侧实测值
  *              （慢速 9/8 用于探测，初始化完成后不切换 FastMode：本工程
  *                整屏刷完约 7 ms，已经满足 30 Hz，没必要为切换引入不确定性）
  ******************************************************************************
  */

#include "stm32f4xx_hal.h"

#include "board/lcd.h"

#include "core/init.h"

static SRAM_HandleTypeDef s_sram;

/* ---------------------------------------------------------------- 引脚 */

/** FSMC 复用脚（全部 AF12） */
static const struct {
    GPIO_TypeDef *port;
    uint16_t      pin;
} s_fsmc_pins[] = {
    { GPIOG,  GPIO_PIN_10 },    /* NE3  片选 */
    { GPIOD,  GPIO_PIN_13 },    /* A18  RS / D/CX */
    { GPIOD,  GPIO_PIN_14 },    /* D0 */
    { GPIOD,  GPIO_PIN_15 },    /* D1 */
    { GPIOD,  GPIO_PIN_0  },    /* D2 */
    { GPIOD,  GPIO_PIN_1  },    /* D3 */
    { GPIOE,  GPIO_PIN_7  },    /* D4 */
    { GPIOE,  GPIO_PIN_8  },    /* D5 */
    { GPIOE,  GPIO_PIN_9  },    /* D6 */
    { GPIOE,  GPIO_PIN_10 },    /* D7 */
    { GPIOD,  GPIO_PIN_4  },    /* NOE  读选通 */
    { GPIOD,  GPIO_PIN_5  },    /* NWE  写选通 */
};

static int lcd_gpio_init(void)
{
    GPIO_InitTypeDef gpio = { 0 };

    __HAL_RCC_GPIOD_CLK_ENABLE();
    __HAL_RCC_GPIOE_CLK_ENABLE();
    __HAL_RCC_GPIOF_CLK_ENABLE();
    __HAL_RCC_GPIOG_CLK_ENABLE();
    __HAL_RCC_FSMC_CLK_ENABLE();

    /* FSMC 复用脚：上拉 + 高速，8 位总线在 20 MHz 级别的读写需要陡沿 */
    gpio.Mode      = GPIO_MODE_AF_PP;
    gpio.Pull      = GPIO_PULLUP;
    gpio.Speed     = GPIO_SPEED_FREQ_VERY_HIGH;
    gpio.Alternate = GPIO_AF12_FSMC;
    for (uint32_t i = 0; i < (sizeof(s_fsmc_pins) / sizeof(s_fsmc_pins[0])); i++) {
        gpio.Pin = s_fsmc_pins[i].pin;
        HAL_GPIO_Init(s_fsmc_pins[i].port, &gpio);
    }

    /* RST = PD3（低有效），BL = PF9（高有效）：普通推挽输出 */
    gpio.Mode      = GPIO_MODE_OUTPUT_PP;
    gpio.Pull      = GPIO_NOPULL;
    gpio.Speed     = GPIO_SPEED_FREQ_LOW;
    gpio.Alternate = 0;
    gpio.Pin       = GPIO_PIN_3;
    HAL_GPIO_Init(GPIOD, &gpio);
    gpio.Pin       = GPIO_PIN_9;
    HAL_GPIO_Init(GPIOF, &gpio);

    /* 上电先保持复位、关背光 */
    HAL_GPIO_WritePin(GPIOD, GPIO_PIN_3, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(GPIOF, GPIO_PIN_9, GPIO_PIN_RESET);
    return 0;
}

static int lcd_fsmc_init(void)
{
    FSMC_NORSRAM_TimingTypeDef timing_w = { 0 };    /* 写：BTR 之外的 BWTR */
    FSMC_NORSRAM_TimingTypeDef timing_r = { 0 };    /* 读：BTR */

    s_sram.Instance = FSMC_NORSRAM_DEVICE;
    s_sram.Extended = FSMC_NORSRAM_EXTENDED_DEVICE;

    /* 8 位数据、SRAM 模式、写使能、异步 */
    s_sram.Init.NSBank             = FSMC_NORSRAM_BANK3;    /* NE3 → 0x68000000 */
    s_sram.Init.DataAddressMux     = FSMC_DATA_ADDRESS_MUX_DISABLE;
    s_sram.Init.MemoryType         = FSMC_MEMORY_TYPE_SRAM;
    s_sram.Init.MemoryDataWidth    = FSMC_NORSRAM_MEM_BUS_WIDTH_8;
    s_sram.Init.BurstAccessMode    = FSMC_BURST_ACCESS_MODE_DISABLE;
    s_sram.Init.WaitSignalPolarity = FSMC_WAIT_SIGNAL_POLARITY_LOW;
    s_sram.Init.WrapMode           = FSMC_WRAP_MODE_DISABLE;
    s_sram.Init.WaitSignalActive   = FSMC_WAIT_TIMING_BEFORE_WS;
    s_sram.Init.WriteOperation     = FSMC_WRITE_OPERATION_ENABLE;
    s_sram.Init.WaitSignal         = FSMC_WAIT_SIGNAL_DISABLE;
    /* 扩展模式：读用 BTR、写用 BWTR，两套时序分开。
     * 读必须比写慢得多——ST7789 的读数据要几十纳秒才稳定，
     * 用写时序去读会读回全 0 或错位（本项目第一版就是这样，GRAM 读回 64 个像素全错）。 */
    s_sram.Init.ExtendedMode       = FSMC_EXTENDED_MODE_ENABLE;
    s_sram.Init.AsynchronousWait   = FSMC_ASYNCHRONOUS_WAIT_DISABLE;
    s_sram.Init.WriteBurst         = FSMC_WRITE_BURST_DISABLE;
#ifdef FSMC_ACCESS_MODE_A
    s_sram.Init.PageSize           = FSMC_PAGE_SIZE_NONE;   /* 部分 HAL 版本没有这两项 */
#endif

    /* 写时序：地址建立 9、数据建立 8 HCLK（约 54 / 48 ns @168 MHz）。
     *
     * 只有 ADDSET / DATAST 与模式 A 有关；ADDHLD / CLKDIV / DATALAT / BUSTURN
     * 是模式 B/C/D 用的，全部置 0。第一版把它们设成非 0（1/2/2/1），
     * 结果读通路读回来的东西每次都不一样——ID 一次是 00 81 B3，一次是 B3 81 81。
     * 星火一号 SDK 的 drv_lcd.c 是只设 ADDSET/DATAST 的这个组合。 */
    timing_w.AddressSetupTime      = 9;
    timing_w.AddressHoldTime       = 0;
    timing_w.DataSetupTime         = 8;
    timing_w.BusTurnAroundDuration = 0;
    timing_w.CLKDivision           = 0;
    timing_w.DataLatency           = 0;
    timing_w.AccessMode            = FSMC_ACCESS_MODE_A;

    /* 读时序：地址建立 15、数据建立 60 HCLK（约 89 / 357 ns），比写慢得多。
     * ST7789 的读数据要几十纳秒才稳定，用写时序读会读到全 0 或错位。 */
    timing_r.AddressSetupTime      = 15;
    timing_r.AddressHoldTime       = 0;
    timing_r.DataSetupTime         = 60;
    timing_r.BusTurnAroundDuration = 0;
    timing_r.CLKDivision           = 0;
    timing_r.DataLatency           = 0;
    timing_r.AccessMode            = FSMC_ACCESS_MODE_A;

    return (HAL_SRAM_Init(&s_sram, &timing_r, &timing_w) == HAL_OK) ? 0 : -1;
}

/* ---------------------------------------------------------------- 对外 */

void Lcd_Hw_Reset(void)
{
    HAL_GPIO_WritePin(GPIOD, GPIO_PIN_3, GPIO_PIN_RESET);
    HAL_Delay(20);                          /* 数据手册要求 >10 µs，给足 */
    HAL_GPIO_WritePin(GPIOD, GPIO_PIN_3, GPIO_PIN_SET);
    HAL_Delay(120);                         /* 复位后至少等 120 ms 才能发命令 */
}

void Lcd_TePin_Init(void)
{
    GPIO_InitTypeDef gpio = { 0 };

    __HAL_RCC_GPIOD_CLK_ENABLE();
    gpio.Pin  = GPIO_PIN_6;
    gpio.Mode = GPIO_MODE_INPUT;
    gpio.Pull = GPIO_PULLUP;
    HAL_GPIO_Init(GPIOD, &gpio);
}

int Lcd_TePin_Read(void)
{
    return (HAL_GPIO_ReadPin(GPIOD, GPIO_PIN_6) == GPIO_PIN_SET) ? 1 : 0;
}

void Lcd_Backlight(int on)
{
    HAL_GPIO_WritePin(GPIOF, GPIO_PIN_9, on ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

int Lcd_Bus_Init(void)
{
    if (lcd_gpio_init() != 0) {
        return -1;
    }
    if (lcd_fsmc_init() != 0) {
        return -1;
    }
    Lcd_Hw_Reset();
    Lcd_Backlight(1);
    return 0;
}

/* 引脚必须在 FSMC 之前配好；显示屏设备初始化（PRE_KERNEL_2）依赖这一级 */
SYS_INIT(Lcd_Bus_Init, PRE_KERNEL_1, 25);
