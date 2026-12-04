/**
  ******************************************************************************
  * @file    stm32f4xx_hal_conf.h
  * @brief   星火一号 (STM32F407ZGTx) 的精简 HAL 配置。
  *
  *          只打开本项目用得到的模块：RCC / GPIO / CORTEX / PWR / FLASH / DMA / EXTI。
  *          需要串口、SPI、TIM 等外设时，在此打开对应 HAL_XXX_MODULE_ENABLED，
  *          并把 vendor/stm32/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_xxx.c 加入
  *          vendor/stm32/CMakeLists.txt 的 HAL_SOURCES。
  ******************************************************************************
  */

#ifndef __STM32F4xx_HAL_CONF_H
#define __STM32F4xx_HAL_CONF_H

#ifdef __cplusplus
extern "C" {
#endif

/* ########################## Module Selection ############################## */

#define HAL_MODULE_ENABLED
#define HAL_RCC_MODULE_ENABLED
#define HAL_GPIO_MODULE_ENABLED
#define HAL_EXTI_MODULE_ENABLED
#define HAL_DMA_MODULE_ENABLED
#define HAL_CORTEX_MODULE_ENABLED
#define HAL_PWR_MODULE_ENABLED
#define HAL_FLASH_MODULE_ENABLED
#define HAL_UART_MODULE_ENABLED
#define HAL_SRAM_MODULE_ENABLED     /* FSMC（LCD 的 8080 并口） */
#define HAL_SPI_MODULE_ENABLED      /* SPI2：板载 W25Q64 */

/* ########################## Oscillator Values ############################# */

/**
  * @brief 星火一号板载晶振为 8MHz（原理图 HSE = 8M）。
  *        PLL: 8MHz / M(4) * N(168) / P(2) = 168MHz，与 SDK 中
  *        board/board.c::SystemClock_Config() 完全一致。
  */
#if !defined(HSE_VALUE)
  #define HSE_VALUE               8000000U
#endif
#if !defined(HSE_STARTUP_TIMEOUT)
  #define HSE_STARTUP_TIMEOUT     100U
#endif
#if !defined(HSI_VALUE)
  #define HSI_VALUE               16000000U
#endif
#if !defined(LSI_VALUE)
  #define LSI_VALUE               32000U
#endif
#if !defined(LSE_VALUE)
  #define LSE_VALUE               32768U
#endif
#if !defined(LSE_STARTUP_TIMEOUT)
  #define LSE_STARTUP_TIMEOUT     5000U
#endif
#if !defined(EXTERNAL_CLOCK_VALUE)
  #define EXTERNAL_CLOCK_VALUE    12288000U
#endif

/* ########################## System Configuration ########################## */

#define  VDD_VALUE                    3300U
#define  TICK_INT_PRIORITY            0x0FU   /* HAL tick 用最低优先级，uC/OS-II 会重新配置 SysTick */
#define  USE_RTOS                     0U
#define  PREFETCH_ENABLE              1U
#define  INSTRUCTION_CACHE_ENABLE     1U
#define  DATA_CACHE_ENABLE            1U

#define  USE_SPI_CRC                  0U

/* ########################## Assert Selection ############################## */
/* #define USE_FULL_ASSERT    1U */

#ifdef USE_FULL_ASSERT
  #define assert_param(expr) ((expr) ? (void)0U : assert_failed((uint8_t *)__FILE__, __LINE__))
  void assert_failed(uint8_t *file, uint32_t line);
#else
  #define assert_param(expr) ((void)0U)
#endif

/* ########################## Module Inclusion ############################## */

#ifdef HAL_RCC_MODULE_ENABLED
  #include "stm32f4xx_hal_rcc.h"
#endif
#ifdef HAL_GPIO_MODULE_ENABLED
  #include "stm32f4xx_hal_gpio.h"
#endif
#ifdef HAL_EXTI_MODULE_ENABLED
  #include "stm32f4xx_hal_exti.h"
#endif
#ifdef HAL_DMA_MODULE_ENABLED
  #include "stm32f4xx_hal_dma.h"
#endif
#ifdef HAL_CORTEX_MODULE_ENABLED
  #include "stm32f4xx_hal_cortex.h"
#endif
#ifdef HAL_FLASH_MODULE_ENABLED
  #include "stm32f4xx_hal_flash.h"
#endif
#ifdef HAL_UART_MODULE_ENABLED
  #include "stm32f4xx_hal_uart.h"
#endif
#ifdef HAL_SRAM_MODULE_ENABLED
  #include "stm32f4xx_hal_sram.h"
#endif
#ifdef HAL_SPI_MODULE_ENABLED
  #include "stm32f4xx_hal_spi.h"
#endif
#ifdef HAL_PWR_MODULE_ENABLED
  #include "stm32f4xx_hal_pwr.h"
#endif
#ifdef HAL_MODULE_ENABLED
  #include "stm32f4xx_hal.h"
#endif

#ifdef __cplusplus
}
#endif

#endif /* __STM32F4xx_HAL_CONF_H */
