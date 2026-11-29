# 项目需求、原则与设计

范围：星火一号（STM32F407ZGTx）上的 uC/OS-II LED 与按键演示工程。状态：当前有效。

本工程把野火 STM32F103 的 uC/OS-II 单任务 LED 例程移植到星火一号板，并扩展为两个任务加按键控制。
带编号的需求与验收条件在[需求](requirements/uos-led-demo.md)，本页说明原则、设计与限制。

## 需求

使用者是正在学习 uC/OS-II 的开发者：需要一个能在真实板子上运行、能看懂、能改的最小内核例程。
目标、范围与非目标写在[需求](requirements/uos-led-demo.md)开头的“使用者与场景”一节。

## 原则

**内核不动，只换移植层。** `uCOS-II/Source/` 下的内核源码保持 Micrium 原样，不为了适配板子修改。
换 CPU 时只改 `uCOS-II/Ports/`（移植层）和 `BSP/`（板级）。这样升级内核或换板时改动范围可预期。

**不用硬件浮点。** 本移植层是 CM4 通用版，只保存 R4-R11，不保存 FPU 的 S16-S31，
因此整个工程以 `-mfloat-abi=soft` 编译。理由与代价见[软浮点决策](decisions/soft-float-abi.md)。

**默认配置集中在一个地方。** 任务优先级与栈大小在 `APP/app_cfg.h`，
内核配置在 `APP/os_cfg.h`，编译选项在 `CMakeLists.txt` 与 `cmake/arm-none-eabi.cmake`。
文档不复制这些数值的另一份副本，只写规则与依据。

**验证以板子上的实际行为为准。** 能读寄存器证明的结论就读寄存器证明，
命令行的输出不是结论，功能是否生效要落到 `tools/verify.sh` 的检查项上。

## 设计

### 模块与入口

| 模块 | 职责 | 入口 |
|---|---|---|
| 应用层 | 任务与共享控制参数 | `APP/app.c`、`APP/app.h` |
| 板级支持 | 时钟、节拍、LED、按键的初始化与驱动 | `BSP/` |
| 移植层 | Cortex-M4 上下文切换与临界区 | `uCOS-II/Ports/` |
| 内核 | uC/OS-II 本体，不修改 | `uCOS-II/Source/` |
| 启动与器件 | CMSIS、启动文件、HAL | `Drivers/` |
| 构建 | CMake 工程、工具链、链接脚本 | `CMakeLists.txt`、`cmake/`、`STM32F407ZGTx_FLASH.ld` |
| 验证 | 构建期静态检查与运行时自检 | `tools/verify.sh`、`tests/bringup_led.c` |

### 任务划分

| 任务 | 优先级 | 栈（OS_STK） | 行为 |
|---|---|---|---|
| `Task_LED` | `LED_TASK_PRIO` | `LED_TASK_STK_SIZE` | 读取控制参数快照，按模式输出 LED，然后延时 |
| `Task_KEY` | `KEY_TASK_PRIO` | `KEY_TASK_STK_SIZE` | 每 10ms 扫描按键，消抖后修改控制参数 |
| 统计任务 | 62 | `OS_TASK_STAT_STK_SIZE` | 计算 CPU 占用率，由 `OSStatInit()` 启动 |
| 空闲任务 | 63 | `OS_TASK_IDLE_STK_SIZE` | `OSIdleCtr++`，统计占用率的基础 |

具体数值只写在 `APP/app_cfg.h`。优先级数字越小越高；统计任务和空闲任务占最低两级，用户任务不能使用。

两个用户任务通过共享控制块 `s_ctrl`（模式、延时、暂停标志）通信，用互斥量保护。
互斥量的 PIP 必须比所有使用它的任务优先级都高，原因见[排障手册](guides/troubleshooting.md#互斥量把任务锁死)。

### LED 显示模式

`APP/app.c` 里的 `led_mode_t` 定义模式，按键 KEY0 循环切换：

| 模式标识 | 效果 |
|---|---|
| `LED_MODE_TRIO` | 红 → 蓝 → 红蓝同亮 → 全灭 |
| `LED_MODE_BLINK_R` | 只闪红灯 |
| `LED_MODE_BLINK_B` | 只闪蓝灯 |
| `LED_MODE_ALTERNATE` | 红蓝交替 |
| `LED_MODE_SOS` | 红灯摩尔斯码 SOS，步长为延时参数的三分之一 |

新增模式要同时改 `led_mode_t`、`Led_Output()` 里的分支和本表；本表与源码的对账由
`docs/wiki.json` 的 `reconcile` 检查。

### 时钟与节拍

系统时钟由 `BSP/clock.c` 的 `SystemClock_Config()` 配置为 168MHz（HSE 8MHz 经 PLL，
M=4、N=168、P=2），AHB 168MHz、APB1 42MHz、APB2 84MHz。
SysTick 由 `BSP/bsp.c` 的 `SysTick_init()` 配置为 `SystemCoreClock / OS_TICKS_PER_SEC`，
即 1kHz 节拍，并使用最低中断优先级，使 PendSV 不会被节拍中断抢占。

### 引脚

| 功能 | 引脚 | 有效电平 |
|---|---|---|
| LED 红 | PF12 | 低电平点亮（共阳） |
| LED 蓝 | PF11 | 低电平点亮（共阳） |
| KEY0 / LEFT | PC0 | 低电平表示按下 |
| KEY1 / DOWN | PC1 | 低电平表示按下 |
| KEY2 / RIGHT | PC4 | 低电平表示按下 |
| WK_UP / UP | PC5 | 低电平表示按下 |

引脚定义只写在 `BSP/led.h` 与 `BSP/key.h`，本表供阅读，不作为编译依据。

### 上下文切换与向量表

移植层 `uCOS-II/Ports/os_cpu_a.S` 用 GNU as 语法重写自 Micrium 的 Keil 版本，逻辑逐条对应：
保存与恢复 `PRIMASK`、`OSStartHighRdy` 触发首次切换、`OSCtxSw` 与 `OSIntCtxSw` 置位 PendSV、
PendSV 中保存与恢复 R4-R11。

启动文件 `startup_stm32f407xx.s` 里的 `PendSV_Handler` 是弱符号，移植层用
`.thumb_set` 把它指向 `OS_CPU_PendSVHandler`，因此启动文件不需要修改。
取舍与替代方案见[移植层与向量表决策](decisions/port-and-vector-table.md)。

## 已知限制

- 不使用硬件浮点，任务里出现的浮点运算由软件实现；需要硬浮点时须换成保存 FPU 寄存器的移植层。
- RGB LED 只引出了红、蓝两路，没有绿色。
- 工程没有 CMake 单元测试，能自动验证的是构建、文档检查和依赖板子的 `tools/verify.sh`。
- `tools/verify.sh` 依赖 `STM32_Programmer_CLI` 与已连接的 ST-Link，不能在无板环境运行。

## 维护与实践

**用寄存器读数判断程序是否真的在跑。** 程序“看起来卡住”时，先读 `E000ED08`（VTOR）
确认启动代码执行过，再读 `E000E014`（SysTick 重装载值）确认节拍周期，
最后读业务变量。读数前确认调试器没有复位目标，方法见
[排障手册](guides/troubleshooting.md#读到的变量像上次运行的残留)。

**先跑对照固件区分层次。** 现象可疑但不确定是内核问题还是板级问题时，烧
`tests/bringup_led.c`（`bringup_led` 目标，纯 HAL 点灯，不跑 uC/OS-II）。
它正常而主固件不正常，问题就在应用或移植层；两者都不正常，问题在板级、时钟或工具链。
