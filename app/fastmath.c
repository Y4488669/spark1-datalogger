/**
  ******************************************************************************
  * @file    fastmath.c
  * @brief   自带的 sinf / cosf / sqrtf（见 fastmath.h）
  ******************************************************************************
  */

#include "app/fastmath.h"

/* 把角度归约到 [-π, π] */
static float wrap_pi(float x)
{
    while (x > FM_PI) {
        x -= FM_TWO_PI;
    }
    while (x < -FM_PI) {
        x += FM_TWO_PI;
    }
    return x;
}

/* [-π/4, π/4] 上的 sin：7 阶泰勒，绝对误差 < 1e-7 */
static float sin_small(float x)
{
    const float x2 = x * x;

    return x * (1.0f - (x2 * (1.0f / 6.0f)) + (x2 * x2 * (1.0f / 120.0f)) -
                (x2 * x2 * x2 * (1.0f / 5040.0f)));
}

/* [0, π/4] 上的 cos：6 阶泰勒 */
static float cos_small(float x)
{
    const float x2 = x * x;

    return 1.0f - (x2 * 0.5f) + (x2 * x2 * (1.0f / 24.0f)) -
           (x2 * x2 * x2 * (1.0f / 720.0f));
}

float Fm_Sinf(float x)
{
    x = wrap_pi(x);

    /* 用奇对称把 x 折到 [0, π] */
    if (x < 0.0f) {
        return -Fm_Sinf(-x);
    }
    /* sin(π - x) = sin(x) */
    if (x > FM_HALF_PI) {
        x = FM_PI - x;
    }
    /* [π/4, π/2] 上换成 cos(π/2 - x)，自变量落在 [0, π/4] */
    if (x > (FM_PI * 0.25f)) {
        return cos_small(FM_HALF_PI - x);
    }
    return sin_small(x);
}

float Fm_Cosf(float x)
{
    return Fm_Sinf(x + FM_HALF_PI);
}

float Fm_Sqrtf(float x)
{
    float r = 0.0f;

    if (x <= 0.0f) {
        return 0.0f;
    }
    /* 必须用内联汇编：__builtin_sqrtf 在 -fmath-errno（默认）下仍会调用 libm 的
     * sqrtf（要设置 errno），而本工程用 nano.specs，库里没有它。
     * 非 ARM 平台（主机上跑精度自检）退回牛顿迭代。 */
#if defined(__arm__)
    __asm volatile ("vsqrt.f32 %0, %1" : "=&t" (r) : "t" (x));
#else
    r = x;
    for (int i = 0; i < 24; i++) {
        r = 0.5f * (r + (x / r));
    }
#endif
    return r;
}
