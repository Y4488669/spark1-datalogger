/**
  ******************************************************************************
  * @file    key.c
  * @brief   星火一号板载按键驱动（PC0/PC1/PC4/PC5，低电平有效，软件消抖）
  *
  *          这个驱动是"非阻塞"的：不自己延时，由调用它的任务按固定周期
  *          （KEY_SCAN_PERIOD_MS）轮询，消抖靠计数实现，不占用 CPU 空转。
  *          这样 KEY 任务可以用 OSTimeDlyHMSM() 让出 CPU，符合 RTOS 的用法。
  ******************************************************************************
  */

#include "board/key.h"

static uint8_t key_stable;              /* 消抖后的稳定状态，bit0..3 */
static uint8_t key_count[4];            /* 每个键的连续不一致计数 */

/**
  * @brief  初始化按键 GPIO：PC0/PC1/PC4/PC5 输入 + 内部上拉
  */
void KEY_GPIO_Config(void)
{
    GPIO_InitTypeDef GPIO_InitStruct = {0};

    __HAL_RCC_GPIOC_CLK_ENABLE();

    GPIO_InitStruct.Pin  = KEY_ALL_PINS;
    GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
    GPIO_InitStruct.Pull = GPIO_PULLUP;      /* 外部已有 10K 上拉，这里再加内部上拉更稳 */
    HAL_GPIO_Init(KEY_PORT, &GPIO_InitStruct);

    key_stable = 0;
    for (uint8_t i = 0; i < 4u; i++)
    {
        key_count[i] = 0;
    }
}

/**
  * @brief  读按键原始状态（未消抖）
  * @return bit0 = KEY0, bit1 = KEY1, bit2 = KEY2, bit3 = WK_UP；1 表示按下
  */
uint8_t KEY_ReadRaw(void)
{
    uint8_t state = 0u;

    if (HAL_GPIO_ReadPin(KEY_PORT, KEY0_PIN)  == GPIO_PIN_RESET) { state |= 0x01u; }
    if (HAL_GPIO_ReadPin(KEY_PORT, KEY1_PIN)  == GPIO_PIN_RESET) { state |= 0x02u; }
    if (HAL_GPIO_ReadPin(KEY_PORT, KEY2_PIN)  == GPIO_PIN_RESET) { state |= 0x04u; }
    if (HAL_GPIO_ReadPin(KEY_PORT, KEY_UP_PIN) == GPIO_PIN_RESET) { state |= 0x08u; }

    return state;
}

/**
  * @brief  按键扫描（消抖 + 只在按下沿产生事件）
  * @note   必须在任务里每 KEY_SCAN_PERIOD_MS 调用一次
  * @return 本次产生的事件；无事件返回 KEY_EVENT_NONE
  */
key_event_t KEY_Scan(void)
{
    uint8_t      raw = KEY_ReadRaw();
    key_event_t  ev  = KEY_EVENT_NONE;

    for (uint8_t i = 0; i < 4u; i++)
    {
        uint8_t bit = (uint8_t)(1u << i);

        if ((raw & bit) != (key_stable & bit))
        {
            /* 电平与稳定状态不一致：累计，够 KEY_DEBOUNCE_COUNT 次就认定新状态 */
            if (++key_count[i] >= KEY_DEBOUNCE_COUNT)
            {
                key_count[i] = 0u;
                if ((raw & bit) != 0u)
                {
                    key_stable |= bit;                              /* 稳定为按下 */
                    if (ev == KEY_EVENT_NONE)
                    {
                        ev = (key_event_t)(KEY_EVENT_KEY0 + i);      /* 只报按下沿 */
                    }
                }
                else
                {
                    key_stable &= (uint8_t)~bit;                     /* 稳定为松开 */
                }
            }
        }
        else
        {
            key_count[i] = 0u;                                      /* 电平一致，清计数 */
        }
    }

    return ev;
}
