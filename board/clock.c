/**
  ******************************************************************************
  * @file    clock.c
  * @brief   星火一号系统时钟配置（HSE 8MHz -> SYSCLK 168MHz）
  *
  *          与 SDK 中 projects/<例程>/board/board.c 的 SystemClock_Config() 等价，
  *          去掉了本项目用不到的 LSE/LSI/RTC 部分。
  *
  *          AHB  = 168MHz
  *          APB1 =  42MHz (HCLK/4)
  *          APB2 =  84MHz (HCLK/2)
  ******************************************************************************
  */

#include "stm32f4xx.h"
#include "board/board.h"   /* Error_Handler() */
#include "board/clock.h"

void SystemClock_Config(void)
{
    RCC_OscInitTypeDef RCC_OscInitStruct = {0};
    RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

    /* 打开 PWR 时钟，设置调压器为 Scale1（168MHz 必需） */
    __HAL_RCC_PWR_CLK_ENABLE();
    __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

    /* HSE 8MHz + PLL: 8/4*168/2 = 168MHz */
    RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
    RCC_OscInitStruct.HSEState       = RCC_HSE_ON;
    RCC_OscInitStruct.PLL.PLLState   = RCC_PLL_ON;
    RCC_OscInitStruct.PLL.PLLSource  = RCC_PLLSOURCE_HSE;
    RCC_OscInitStruct.PLL.PLLM       = 4U;
    RCC_OscInitStruct.PLL.PLLN       = 168U;
    RCC_OscInitStruct.PLL.PLLP       = RCC_PLLP_DIV2;
    RCC_OscInitStruct.PLL.PLLQ       = 7U;
    if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
    {
        Error_Handler();
    }

    /* HCLK = SYSCLK = 168MHz, APB1 = /4, APB2 = /2 */
    RCC_ClkInitStruct.ClockType      = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK |
                                       RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
    RCC_ClkInitStruct.SYSCLKSource   = RCC_SYSCLKSOURCE_PLLCLK;
    RCC_ClkInitStruct.AHBCLKDivider  = RCC_SYSCLK_DIV1;
    RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV4;
    RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV2;
    if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_5) != HAL_OK)
    {
        Error_Handler();
    }

    /* 更新 CMSIS 里的 SystemCoreClock 变量（供 SysTick / HAL 使用） */
    SystemCoreClockUpdate();
}
