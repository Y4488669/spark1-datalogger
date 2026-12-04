/**
  ******************************************************************************
  * @file    fft.h
  * @brief   1024 点实数 FFT（Hann 窗 + radix-2），给频谱页用
  *
  *          移植自 Zephyr 侧 spark1_datalogger/src/dl_fft.c（183 行）。
  *          采样率 200 Hz、N = 1024 ⇒ 频率分辨率 0.1953125 Hz，
  *          可分析 0..100 Hz。
  *
  *          用法：每采到一个样本调用 Fft_Push()；够 N 个之后 Fft_Ready() 为真，
  *          调 Fft_Compute() 取幅度谱。
  *
  *          幅度归一化：Hann 窗会把幅度压掉一半，所以乘 4/N，
  *          这样"1 g 的正弦"在频谱上的峰值就是 1000（毫重力）。
  ******************************************************************************
  */

#ifndef APP_FFT_H_
#define APP_FFT_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FFT_SIZE        1024u
/** 只保留前一半（0..Nyquist），DC 到 100 Hz */
#define FFT_BINS        (FFT_SIZE / 2u)
/** 采样率（与采样任务一致） */
#define FFT_SAMPLE_HZ   200u
/** 每个 bin 的频率间隔 = FFT_SAMPLE_HZ / FFT_SIZE */
#define FFT_BIN_HZ      ((float)FFT_SAMPLE_HZ / (float)FFT_SIZE)

/** @brief 初始化窗与旋转表（幂等） */
void Fft_Init(void);

/** @brief 推入一个样本（单位随调用者，本工程用毫重力） */
void Fft_Push(float value);

/** @brief 是否已攒够一个整窗 */
int Fft_Ready(void);

/**
  * @brief 计算幅度谱
  * @param mag 长度 FFT_BINS 的输出缓冲区（0..100 Hz）
  * @return 0 成功；-1 还没攒够样本
  */
int Fft_Compute(float *mag);

/** @brief 当前窗口的 RMS（去掉 DC、补偿窗增益） */
float Fft_Rms(void);

/** @brief 在 mag[] 里找峰值：返回 bin 号，*out_mag 给出峰值幅度 */
uint32_t Fft_PeakBin(const float *mag, float *out_mag);

/* ---------------------------------------------- 供 tools/verify-fft.sh 读 */
extern volatile uint32_t g_fft_computes;    /* 计算次数 */
extern volatile uint32_t g_fft_us;          /* 最近一次计算耗时 */
extern volatile uint32_t g_fft_selftest_peak_bin;  /* 自检：正弦峰值所在 bin */
extern volatile int32_t  g_fft_selftest_ok; /* 自检：峰值频率与幅度都对 */
extern volatile float    g_fft_selftest_peak;      /* 自检：峰值幅度 */
extern volatile float    g_fft_live_peak_hz;       /* 实时：峰值频率 */
extern volatile float    g_fft_live_peak_mg;       /* 实时：峰值幅度 */

#ifdef __cplusplus
}
#endif

#endif /* APP_FFT_H_ */
