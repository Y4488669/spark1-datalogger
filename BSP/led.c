/**
  ******************************************************************************
  * @file    led.c
  * @brief   星火一号板载 RGB LED 驱动（PF12 红 / PF11 蓝，共阳低电平点亮）
  ******************************************************************************
  */

#include "led.h"

/**
  * @brief  初始化 LED 用到的 GPIO：PF11 / PF12 推挽输出，默认输出高电平（全灭）
  */
void LED_GPIO_Config(void)
{
    GPIO_InitTypeDef GPIO_InitStruct = {0};

    __HAL_RCC_GPIOF_CLK_ENABLE();

    /* 先写高电平（熄灭共阳 LED），避免初始化瞬间闪一下 */
    HAL_GPIO_WritePin(LED_GPIO_PORT, LED_R_PIN | LED_B_PIN, GPIO_PIN_SET);

    GPIO_InitStruct.Pin   = LED_R_PIN | LED_B_PIN;
    GPIO_InitStruct.Mode  = GPIO_MODE_OUTPUT_PP;
    GPIO_InitStruct.Pull  = GPIO_NOPULL;
    GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(LED_GPIO_PORT, &GPIO_InitStruct);

    HAL_GPIO_WritePin(LED_GPIO_PORT, LED_R_PIN | LED_B_PIN, GPIO_PIN_SET);  /* 全灭 */
}
