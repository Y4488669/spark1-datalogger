/**
  ******************************************************************************
  * @file    fft.c
  * @brief   1024 点 radix-2 FFT（移植自 Zephyr 侧 dl_fft.c）
  *
  *          缓冲全部放在 CCM（0x10000000）：内核紧耦合 RAM，取指与数据不再抢
  *          同一块总线，FFT 期间对采样的扰动更小。CCM 放不了代码与栈，只放数组。
  *
  *          计算量：1024 点 radix-2 约 5120 个蝶形，实测 1~2 ms（硬浮点）。
  ******************************************************************************
  */

#include <string.h>

#include "app/fft.h"
#include "app/fastmath.h"

#include "board/dwt.h"



/* CCM 段：见 STM32F407ZGTx_FLASH.ld 的说明（CCM 只放数据） */
#define FFT_CCM __attribute__((section(".ccmram")))

static FFT_CCM float s_re[FFT_SIZE];
static FFT_CCM float s_im[FFT_SIZE];
static FFT_CCM float s_window[FFT_SIZE];
static FFT_CCM float s_cos[FFT_SIZE / 2u];
static FFT_CCM float s_sin[FFT_SIZE / 2u];
static FFT_CCM float s_ring[FFT_SIZE];
static FFT_CCM uint16_t s_bitrev[FFT_SIZE];

static uint32_t s_ring_pos;
static uint32_t s_ring_count;
static int      s_initialised;

volatile uint32_t g_fft_computes;
volatile uint32_t g_fft_us;
volatile uint32_t g_fft_selftest_peak_bin;
volatile int32_t  g_fft_selftest_ok;
volatile float    g_fft_selftest_peak;
volatile float    g_fft_live_peak_hz;
volatile float    g_fft_live_peak_mg;

void Fft_Init(void)
{
    if (s_initialised) {
        return;
    }

    for (uint32_t i = 0; i < FFT_SIZE; i++) {
        /* Hann 窗：0.5 - 0.5 cos(2πi/(N-1)) */
        s_window[i] = 0.5f - 0.5f * Fm_Cosf(2.0f * FM_PI * (float)i /
                                         (float)(FFT_SIZE - 1u));

        /* 位反转表：radix-2 原地蝶形要求输入按位倒序 */
        {
            uint32_t v = i;
            uint32_t r = 0u;

            for (int b = 0; b < 10; b++) {
                r = (r << 1) | (v & 1u);
                v >>= 1;
            }
            s_bitrev[i] = (uint16_t)r;
        }
    }

    for (uint32_t i = 0; i < (FFT_SIZE / 2u); i++) {
        const float angle = -2.0f * FM_PI * (float)i / (float)FFT_SIZE;

        s_cos[i] = Fm_Cosf(angle);
        s_sin[i] = Fm_Sinf(angle);
    }

    s_ring_pos = 0u;
    s_ring_count = 0u;
    s_initialised = 1;
}

void Fft_Push(float value)
{
    s_ring[s_ring_pos] = value;
    s_ring_pos = (s_ring_pos + 1u) % FFT_SIZE;
    if (s_ring_count < FFT_SIZE) {
        s_ring_count++;
    }
}

int Fft_Ready(void)
{
    return (s_ring_count >= FFT_SIZE) ? 1 : 0;
}

/** @brief 把环形缓冲展开成时间序列，去均值并加窗 */
static void fft_load_frame(void)
{
    float mean = 0.0f;
    uint32_t idx = s_ring_pos;

    for (uint32_t i = 0; i < FFT_SIZE; i++) {
        s_re[i] = s_ring[idx];
        idx = (idx + 1u) % FFT_SIZE;
        mean += s_re[i];
    }
    mean /= (float)FFT_SIZE;

    for (uint32_t i = 0; i < FFT_SIZE; i++) {
        s_re[i] = (s_re[i] - mean) * s_window[i];
        s_im[i] = 0.0f;
    }
}

static void fft_in_place(void)
{
    /* 位反转置换 */
    for (uint32_t i = 0; i < FFT_SIZE; i++) {
        const uint32_t j = s_bitrev[i];

        if (j > i) {
            float t = s_re[i];

            s_re[i] = s_re[j];
            s_re[j] = t;
            t = s_im[i];
            s_im[i] = s_im[j];
            s_im[j] = t;
        }
    }

    /* 蝶形 */
    for (uint32_t size = 2u; size <= FFT_SIZE; size <<= 1) {
        const uint32_t half = size >> 1;
        const uint32_t step = FFT_SIZE / size;

        for (uint32_t start = 0u; start < FFT_SIZE; start += size) {
            for (uint32_t k = 0u; k < half; k++) {
                const float wr = s_cos[k * step];
                const float wi = s_sin[k * step];
                const uint32_t a = start + k;
                const uint32_t b = a + half;
                const float tr = (s_re[b] * wr) - (s_im[b] * wi);
                const float ti = (s_re[b] * wi) + (s_im[b] * wr);

                s_re[b] = s_re[a] - tr;
                s_im[b] = s_im[a] - ti;
                s_re[a] += tr;
                s_im[a] += ti;
            }
        }
    }
}

int Fft_Compute(float *mag)
{
    uint32_t t0;
    const float scale = 4.0f / (float)FFT_SIZE;     /* 补偿 Hann 窗的 0.5 与单边谱 */

    if ((mag == NULL) || (Fft_Ready() == 0)) {
        return -1;
    }

    t0 = DWT_NowCycles();
    fft_load_frame();
    fft_in_place();

    for (uint32_t i = 0; i < FFT_BINS; i++) {
        mag[i] = Fm_Sqrtf((s_re[i] * s_re[i]) + (s_im[i] * s_im[i])) * scale;
    }

    g_fft_us = (DWT_NowCycles() - t0) / DWT_CyclesPerUs();
    g_fft_computes++;
    return 0;
}

float Fft_Rms(void)
{
    float sum = 0.0f;

    if (Fft_Ready() == 0) {
        return 0.0f;
    }

    fft_load_frame();
    for (uint32_t i = 0; i < FFT_SIZE; i++) {
        const float v = (s_window[i] > 0.001f) ? (s_re[i] / s_window[i]) : 0.0f;

        sum += v * v;
    }
    return Fm_Sqrtf(sum / (float)FFT_SIZE);
}

uint32_t Fft_PeakBin(const float *mag, float *out_mag)
{
    uint32_t best = 0u;
    float best_v = 0.0f;

    if (mag == NULL) {
        if (out_mag != NULL) {
            *out_mag = 0.0f;
        }
        return 0u;
    }

    /* 从 bin 1 开始找：bin 0 是残余直流 */
    for (uint32_t i = 1u; i < FFT_BINS; i++) {
        if (mag[i] > best_v) {
            best_v = mag[i];
            best = i;
        }
    }
    if (out_mag != NULL) {
        *out_mag = best_v;
    }
    return best;
}
