/**
  ******************************************************************************
  * @file    dwt.c
  * @brief   DWT 周期计数器实现（见 dwt.h）
  ******************************************************************************
  */

#include "stm32f4xx_hal.h"

#include "board/dwt.h"

static uint32_t s_cycles_per_us;
static int      s_ready;

void DWT_Init(void)
{
    if (s_ready) {
        return;
    }

    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0u;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

    s_cycles_per_us = (uint32_t)(SystemCoreClock / 1000000u);
    s_ready = 1;
}

uint32_t DWT_CyclesPerUs(void)
{
    return s_cycles_per_us;
}

uint32_t DWT_NowCycles(void)
{
    return DWT->CYCCNT;
}
