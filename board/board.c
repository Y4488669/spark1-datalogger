/**
  ******************************************************************************
  * @file    bsp.c
  * @brief   星火一号板级初始化：每一步用 SYS_INIT 声明，由链接顺序决定执行顺序
  *
  *          改造前的写法是 BSP_Init() 里按固定次序调用四个函数，顺序靠人记。
  *          现在每一步都是独立的 init entry：
  *
  *            EARLY        prio 0   HAL_Init()           NVIC 分组、FLASH 预取
  *            PRE_KERNEL_1 prio 0   SystemClock_Config()  HSE 8MHz → 168MHz
  *            PRE_KERNEL_1 prio 10  SysTick_init()        uC/OS-II 节拍
  *            PRE_KERNEL_1 prio 20  KEY_GPIO_Config()     按键端口
  *
  *          LED 端口的初始化由设备框架负责（board/devices.c 里的 dev_gpiof
  *          与 dev_led_red/blue），见 DEV-09。
  *
  *          Board_Init() 只是把这三段串起来，本身不含任何初始化逻辑。
  ******************************************************************************
  */

#include "includes.h"

#include "core/init.h"
#include "board/clock.h"   /* SystemClock_Config() */

/* ---------------------------------------------------------------- 各步骤 */

#if defined(__ARM_FP)
/**
  * @brief 使能 FPU 与懒惰压栈
  * @note  CPACR 的 CP10/CP11 由 CMSIS 的 SystemInit() 在 __FPU_USED=1 时置位，
  *        这里再显式置一次（不依赖启动文件的编译配置），并明确打开
  *        FPCCR.ASPEN / LSPEN：异常入栈时自动保存浮点帧，出栈前不真正复制，
  *        由硬件在第一次访问时再补（懒惰压栈）。
  */
static int board_fpu_init(void)
{
    SCB->CPACR |= (0xFuL << 20);            /* CP10/CP11 全访问 */
    __DSB();
    __ISB();
    FPU->FPCCR |= (1uL << 31) | (1uL << 30); /* ASPEN | LSPEN */
    return 0;
}

SYS_INIT(board_fpu_init, EARLY, 0);
#endif

/** @brief HAL 基础初始化：NVIC 优先级分组 4、FLASH 预取、SysTick 1ms 初值 */
static int bsp_early_init(void)
{
    HAL_Init();
    return 0;
}

/** @brief HSE 8MHz → SYSCLK 168MHz，AHB 168M / APB1 42M / APB2 84M */
static int bsp_clock_init(void)
{
    SystemClock_Config();
    return 0;
}

/**
  * @brief 用 SysTick 给 uC/OS-II 提供 OS_TICKS_PER_SEC 节拍
  * @note  SysTick_Config() 会把中断优先级设为最低，保证 PendSV 不被节拍抢占。
  *        168MHz / 1000Hz = 168000，远小于 24 位重装载上限。
  */
static int bsp_tick_init(void)
{
    SysTick_Config(SystemCoreClock / OS_TICKS_PER_SEC);
    return 0;
}

/** @brief 按键端口：PC0 / PC1 / PC4 / PC5，输入上拉 */
static int bsp_key_init(void)
{
    KEY_GPIO_Config();
    return 0;
}

/* ---------------------------------------------------------------- 注册 */
/* 级别单词与优先级一起决定顺序，不再依赖函数调用次序 */
SYS_INIT(bsp_early_init, EARLY,         0);
SYS_INIT(bsp_clock_init, PRE_KERNEL_1,  0);
SYS_INIT(bsp_tick_init,  PRE_KERNEL_1, 10);
SYS_INIT(bsp_key_init,   PRE_KERNEL_1, 30);

/** @brief HAL 初始化失败时的兜底：关中断死循环，便于调试器停下看现场 */
void Error_Handler(void)
{
    __disable_irq();
    while (1)
    {
    }
}

/* ---------------------------------------------------------------- 启动入口 */

/**
  * @brief 跑完 OSInit() 之前的三个级别
  * @note  等价于依次调用 sys_init_run_level(EARLY / PRE_KERNEL_1 / PRE_KERNEL_2)。
  *        调用者不必知道里面注册了什么、按什么顺序执行。
  */
void Board_Init(void)
{
    (void)sys_init_run_level(INIT_LEVEL_EARLY);
    (void)sys_init_run_level(INIT_LEVEL_PRE_KERNEL_1);
    (void)sys_init_run_level(INIT_LEVEL_PRE_KERNEL_2);
}
