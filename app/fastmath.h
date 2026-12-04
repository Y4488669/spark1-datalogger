/**
  ******************************************************************************
  * @file    fastmath.h
  * @brief   自带的 sinf / cosf / sqrtf（不依赖 libm）
  *
  *          为什么不用 libm：
  *            - 本工程链接用 `--specs=nano.specs`，newlib-nano 里没有 `sinf`/`cosf`
  *              （链接会报 undefined reference）；
  *            - 反过来引入完整 libm 又要多带几十 KB，与"固件保持小"的目标冲突。
  *
  *          精度：先用 π/2 取模归约到 [-π/4, π/4]，再用 7 阶泰勒多项式，
  *          绝对误差 < 1e-6（对 FFT 的旋转因子与窗函数绰绰有余）。
  *          sqrtf 走 FPU 的 VSQRT.F32 指令（`__builtin_sqrtf`），零开销。
  ******************************************************************************
  */

#ifndef APP_FASTMATH_H_
#define APP_FASTMATH_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FM_PI       3.14159265358979323846f
#define FM_HALF_PI  1.57079632679489661923f
#define FM_TWO_PI   6.28318530717958647692f

/** @brief 正弦，误差 < 1e-6 */
float Fm_Sinf(float x);

/** @brief 余弦，误差 < 1e-6 */
float Fm_Cosf(float x);

/** @brief 平方根（FPU 指令） */
float Fm_Sqrtf(float x);

#ifdef __cplusplus
}
#endif

#endif /* APP_FASTMATH_H_ */
