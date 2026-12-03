/**
  ******************************************************************************
  * @file    bringup_led.c
  * @brief   对照组：不跑 uC/OS-II，只用 HAL + SysTick 轮询延时点灯
  *
  *          用途：当怀疑"是移植层/内核的问题"还是"板子/工具链的问题"时，
  *                先烧这个最小固件。如果这个能正常闪，说明硬件和时钟配置没问题，
  *                问题就在 uC/OS-II 移植层；如果这个也挂，说明是板级/硬件问题。
  *
  *          单独构建：
  *            cmake --build build/Debug --target bringup_led
  *            STM32_Programmer_CLI -c port=SWD -w build/Debug/bringup_led.hex -v -rst
  ******************************************************************************
  */

#include "stm32f4xx_hal.h"

/* 星火一号板载 RGB LED：共阳，低电平点亮 */
#define LED_PORT GPIOF
#define LED_R    GPIO_PIN_12
#define LED_B    GPIO_PIN_11

void Error_Handler(void)
{
    __disable_irq();
    while (1)
    {
    }
}

void SysTick_Handler(void)
{
    HAL_IncTick();
}

static void SystemClock_Config(void)
{
    RCC_OscInitTypeDef RCC_OscInitStruct = {0};
    RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

    __HAL_RCC_PWR_CLK_ENABLE();
    __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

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

    SystemCoreClockUpdate();
}

int main(void)
{
    GPIO_InitTypeDef gpio = {0};

    HAL_Init();
    SystemClock_Config();

    __HAL_RCC_GPIOF_CLK_ENABLE();
    HAL_GPIO_WritePin(LED_PORT, LED_R | LED_B, GPIO_PIN_SET);
    gpio.Pin   = LED_R | LED_B;
    gpio.Mode  = GPIO_MODE_OUTPUT_PP;
    gpio.Pull  = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(LED_PORT, &gpio);

    while (1)
    {
        HAL_GPIO_WritePin(LED_PORT, LED_R, GPIO_PIN_RESET);   /* 红亮 */
        HAL_Delay(500);
        HAL_GPIO_WritePin(LED_PORT, LED_R, GPIO_PIN_SET);

        HAL_GPIO_WritePin(LED_PORT, LED_B, GPIO_PIN_RESET);   /* 蓝亮 */
        HAL_Delay(500);
        HAL_GPIO_WritePin(LED_PORT, LED_B, GPIO_PIN_SET);
    }
}
