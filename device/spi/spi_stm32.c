/**
  ******************************************************************************
  * @file    spi_stm32.c
  * @brief   spi 子系统的 STM32F4 驱动
  *
  *          用 HAL 的阻塞收发：本工程的 SPI 只接一颗 NOR Flash，
  *          一页 256 字节在 10 MHz 下约 200 µs，不值得上 DMA。
  *          调用者（W25Q64 驱动）负责拉片选。
  *
  *          ⚠️ 只支持 APB1 上的 SPI（SPI2/SPI3）：分频按 PCLK1 算。
  ******************************************************************************
  */

#include "stm32f4xx_hal.h"

#include "device/spi/spi_stm32.h"

#include "board/uart.h"

static SPI_HandleTypeDef s_hspi;

/* 分频表：HAL 的宏与真实分频比一一对应，这里成对列出，避免换算错 */
static const uint32_t s_spi_div[]  = { 2u, 4u, 8u, 16u, 32u, 64u, 128u, 256u };
static const uint32_t s_spi_pre[]  = { SPI_BAUDRATEPRESCALER_2,  SPI_BAUDRATEPRESCALER_4,
                                       SPI_BAUDRATEPRESCALER_8,  SPI_BAUDRATEPRESCALER_16,
                                       SPI_BAUDRATEPRESCALER_32, SPI_BAUDRATEPRESCALER_64,
                                       SPI_BAUDRATEPRESCALER_128, SPI_BAUDRATEPRESCALER_256 };

int spi_stm32_init(const struct device *dev)
{
    const struct spi_stm32_config *cfg = (const struct spi_stm32_config *)dev->config;
    uint32_t pclk;
    uint32_t idx = (sizeof(s_spi_div) / sizeof(s_spi_div[0])) - 1u;

    if ((cfg == NULL) || (cfg->instance == NULL)) {
        return -1;
    }

    /* 外设时钟必须在这里开：本工程没有 CubeMX 生成的 HAL_SPI_MspInit，
     * 不开时钟 SPI 会"跑起来但一个字节都发不出去"（JEDEC ID 读回全 0）。 */
    if (cfg->clk_bit == RCC_APB1ENR_SPI2EN) {
        __HAL_RCC_SPI2_CLK_ENABLE();
    } else if (cfg->clk_bit == RCC_APB1ENR_SPI3EN) {
        __HAL_RCC_SPI3_CLK_ENABLE();
    } else {
        Log_Printf("spi: 不认识的时钟位 0x%08lx\n", (unsigned long)cfg->clk_bit);
        return -1;
    }

    pclk = HAL_RCC_GetPCLK1Freq();
    if (cfg->base.clock_hz > 0u) {
        for (uint32_t i = 0; i < (sizeof(s_spi_div) / sizeof(s_spi_div[0])); i++) {
            if ((pclk / s_spi_div[i]) <= cfg->base.clock_hz) {
                idx = i;
                break;
            }
        }
    }

    s_hspi.Instance               = (SPI_TypeDef *)cfg->instance;
    s_hspi.Init.Mode              = SPI_MODE_MASTER;
    s_hspi.Init.Direction         = SPI_DIRECTION_2LINES;
    s_hspi.Init.DataSize          = SPI_DATASIZE_8BIT;
    s_hspi.Init.CLKPolarity       = SPI_POLARITY_LOW;      /* 模式 0，W25Q 支持 */
    s_hspi.Init.CLKPhase          = SPI_PHASE_1EDGE;
    s_hspi.Init.NSS               = SPI_NSS_SOFT;          /* 片选由驱动拉 GPIO */
    s_hspi.Init.BaudRatePrescaler = s_spi_pre[idx];
    s_hspi.Init.FirstBit          = SPI_FIRSTBIT_MSB;
    s_hspi.Init.TIMode            = SPI_TIMODE_DISABLE;
    s_hspi.Init.CRCCalculation    = SPI_CRCCALCULATION_DISABLE;
    s_hspi.Init.CRCPolynomial     = 7u;

    if (HAL_SPI_Init(&s_hspi) != HAL_OK) {
        Log_Printf("spi: 初始化失败\n");
        return -1;
    }
    Log_Printf("spi: PCLK1=%lu Hz，SCLK=%lu Hz\n",
               (unsigned long)pclk, (unsigned long)(pclk / s_spi_div[idx]));
    return 0;
}

static int spi_stm32_write(const struct device *dev, const uint8_t *tx, size_t len)
{
    (void)dev;
    return (HAL_SPI_Transmit(&s_hspi, (uint8_t *)tx, (uint16_t)len, 100u) == HAL_OK) ? 0 : -1;
}

static int spi_stm32_transceive(const struct device *dev, const uint8_t *tx,
                                uint8_t *rx, size_t len)
{
    if (rx == NULL) {
        return spi_stm32_write(dev, tx, len);
    }
    return (HAL_SPI_TransmitReceive(&s_hspi, (uint8_t *)tx, rx, (uint16_t)len, 100u) == HAL_OK)
               ? 0 : -1;
}

const struct spi_driver_api spi_stm32_api = {
    .write      = spi_stm32_write,
    .transceive = spi_stm32_transceive,
};
