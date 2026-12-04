/**
  ******************************************************************************
  * @file    fpu_context.c
  * @brief   浮点上下文切换自检固件（独立目标，不参与主固件）
  *
  *          目的：验证 os_cpu_a.S 的 PendSV 确实保存/恢复了 VFP 寄存器。
  *
  *          两个任务各自维护 8 个 float 状态。每轮先整体乘一个常数，然后
  *          OSTimeDly(1) 让出 CPU（这里必然发生上下文切换），醒来后再除回原值。
  *          如果 S16-S31 没有被正确保存，另一个任务的浮点运算会污染这 8 个值，
  *          除回来就对不上初值，s_fail 会增长。
  *
  *          结果放在 RAM 的全局变量里，由 tools/verify-fpu.sh 用 ST-Link 读：
  *            g_fpu_a_iter / g_fpu_b_iter  两个任务各跑了多少轮
  *            g_fpu_a_sum  / g_fpu_b_sum   最后一次的校验和（初值的异或）
  *            g_fpu_fail                   校验失败次数（必须为 0）
  *            g_fpu_pass                   1 = 通过
  *
  *          构建与烧写：
  *            cmake --build build/Debug --target fpu_context
  *            STM32_Programmer_CLI -c port=SWD -w build/Debug/fpu_context.hex -v -rst
  *            ./tools/verify-fpu.sh build/Debug/fpu_context.elf
  ******************************************************************************
  */

#include <math.h>
#include <string.h>

#include "includes.h"

#include "core/init.h"

#define FPU_TASK_PRIO_A   4
#define FPU_TASK_PRIO_B   5
#define FPU_TASK_STK      256        /* 每任务栈：帧 34 字 + 浮点运算余量 */
#define FPU_STATE_N       8

/* 校验结果：放在 RAM，调试器可读 */
volatile uint32_t g_fpu_a_iter;
volatile uint32_t g_fpu_b_iter;
volatile uint32_t g_fpu_a_sum;
volatile uint32_t g_fpu_b_sum;
volatile uint32_t g_fpu_fail;
volatile uint32_t g_fpu_pass;

static OS_STK s_stk_a[FPU_TASK_STK];
static OS_STK s_stk_b[FPU_TASK_STK];

static float s_state_a[FPU_STATE_N];
static float s_state_b[FPU_STATE_N];

/* 初值：任务 A 用 1..8，任务 B 用 1001..1008。两者差异很大，
 * 一旦发生串扰立刻就能看出来。 */
static void state_init(float *st, float base)
{
    for (uint32_t i = 0u; i < FPU_STATE_N; i++) {
        st[i] = base + (float)i;
    }
}

static uint32_t state_sum(const float *st)
{
    uint32_t sum = 0u;

    for (uint32_t i = 0u; i < FPU_STATE_N; i++) {
        uint32_t bits;

        (void)memcpy(&bits, &st[i], sizeof(bits));
        sum ^= bits;
    }
    return sum;
}

static int state_matches(const float *st, float base)
{
    for (uint32_t i = 0u; i < FPU_STATE_N; i++) {
        if (fabsf(st[i] - (base + (float)i)) > 0.01f) {
            return 0;
        }
    }
    return 1;
}

/* 一轮浮点运算：常量乘除，理论上能原样往返；同时制造大量浮点寄存器压力 */
static const float k_scale = 1.0009765625f;      /* 2^-10 + 1，二进制精确可表示 */

static void fpu_round(float *st)
{
    for (uint32_t i = 0u; i < FPU_STATE_N; i++) {
        st[i] = st[i] * k_scale;
    }
}

static void fpu_unround(float *st)
{
    for (uint32_t i = 0u; i < FPU_STATE_N; i++) {
        st[i] = st[i] / k_scale;
    }
}

static void task_fp(void *p_arg)
{
    uint32_t id = (uint32_t)(uintptr_t)p_arg;
    float *st = (id == 0u) ? s_state_a : s_state_b;
    float base = (id == 0u) ? 1.0f : 1001.0f;
    uint32_t expected = state_sum(st);

    for (;;) {
        fpu_round(st);
        OSTimeDly(1);                   /* 这里被切走：S16-S31 必须由 PendSV 保存 */
        fpu_unround(st);

        uint32_t sum = state_sum(st);

        if (id == 0u) {
            g_fpu_a_sum = sum;
            g_fpu_a_iter++;
        } else {
            g_fpu_b_sum = sum;
            g_fpu_b_iter++;
        }

        if (sum != expected || !state_matches(st, base)) {
            g_fpu_fail++;
            state_init(st, base);       /* 复位后继续跑，便于观察失败次数增长 */
        }

        /* 两个任务都跑够 1000 轮才算通过 */
        if (g_fpu_a_iter > 1000u && g_fpu_b_iter > 1000u && g_fpu_fail == 0u) {
            g_fpu_pass = 1u;
        }

        OSTimeDly(1);
    }
}

int main(void)
{
    Board_Init();
    OSInit();

    state_init(s_state_a, 1.0f);
    state_init(s_state_b, 1001.0f);

    (void)sys_init_run_level(INIT_LEVEL_POST_KERNEL);
    (void)sys_init_run_level(INIT_LEVEL_APPLICATION);

    (void)OSTaskCreate(task_fp, (void *)0u, &s_stk_a[FPU_TASK_STK - 1], FPU_TASK_PRIO_A);
    (void)OSTaskCreate(task_fp, (void *)1u, &s_stk_b[FPU_TASK_STK - 1], FPU_TASK_PRIO_B);

    OSStart();
    return 0;
}
