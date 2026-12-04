# 需求：星火一号 uC/OS-II LED 与按键演示

范围：本仓库的固件行为。状态：当前有效。

## 范围说明

这份需求覆盖 LED/按键演示（`led_demo` 固件）。**该固件已随项目收尾删除**，
这些条目保留作为当时的实现与验收记录；主固件现在是 datalogger。
主固件是 datalogger（`spark1_datalogger`），它的需求在
[数据记录仪需求](datalogger.md)。两个固件共用同一套板级、设备与内核配置。

## 使用者与场景

使用者是想在真实硬件上理解 uC/OS-II 的开发者。典型场景有三种：
把工程烧到星火一号板看多任务调度是否在跑；按需求条目的规则修改 LED 效果或按键行为；
在内核或移植层出问题时按排障手册定位。

范围是 `app/`、`board/`、`device/`、`uCOS-II/Ports/` 与构建脚本。非目标是做出产品级应用、
支持 F103 以外的野火板、提供 CMake 单元测试或把内核改造成其他 RTOS。

## 功能需求

### UOS-01 在星火一号板上运行 uC/OS-II 多任务调度

状态：已验证。

板子上的固件启动后进入 uC/OS-II 调度：LED 任务、按键任务、统计任务和空闲任务同时存在，
用户任务延时期间 CPU 交给空闲任务。

- UOS-01.1 启动完成后 `OSRunning` 为 1，`OSTaskCtr` 等于创建的任务数：
  `led_demo` 固件是 4（LED、按键、统计、空闲），主固件 `spark1_datalogger` 是 9
  （界面、按键、三个采样、样本输出、日志落盘、统计、空闲）。
  `tools/verify.sh` 按 ELF 里有没有采样任务符号自动选期望值。
- UOS-01.2 用户任务都在延时时，`OSPrioCur` 为最低优先级 63，`OSRdyTbl` 只有空闲任务的位置。
- UOS-01.3 `OSIdleCtr` 持续变化，说明空闲任务在跑。
- UOS-01.4 `OSStatRdy` 为 1，`OSCPUUsage` 能读出占用率，说明 `OSStatInit()` 执行完成。

证据：[运行时自检](../../tools/verify.sh)。

### UOS-02 系统时钟与内核节拍正确

状态：已验证。

- UOS-02.1 `RCC->CFGR` 的 `SW` 与 `SWS` 均为 2，`SystemCoreClock` 约 168MHz。
- UOS-02.2 `SysTick->LOAD` 为 167999，节拍周期 1ms。
- UOS-02.3 不接调试器静置 1 秒，`OSTime` 增量在 800 到 1200 之间。

证据：[运行时自检](../../tools/verify.sh)。

### UOS-03 板载 RGB LED 按模式输出

状态：已验证。

LED 是共阳接法，低电平点亮。输出由 `led_mode_t` 决定，步进间隔由控制参数 `delay_ms` 决定。

- UOS-03.1 PF11 与 PF12 配置为推挽输出，GPIOF 时钟已使能。
- UOS-03.2 默认模式下 `GPIOF->ODR` 在红、蓝、红蓝同亮、全灭四种状态间切换。
- UOS-03.3 新增模式时 `led_mode_t`、`Led_Output()` 与 `docs/overview.md` 的模式表保持一致。（人工验证）
  验收核对：UOS-03.3，agent:pi，2026-11-29。
  核对说明：模式表与源码的对账另由 `check` 的 `led-modes` 规则执行。

证据：[运行时自检](../../tools/verify.sh)。

### UOS-04 四个板载按键控制 LED 行为

状态：已验证。

按键低电平有效，带 20ms 软件消抖，只在按下沿产生事件。

- UOS-04.1 按下 KEY0 使模式循环切换，并清除暂停状态。（人工验证）
  验收核对：UOS-04.1，agent:pi，2026-11-29。
- UOS-04.2 按下 KEY1 使 `delay_ms` 减 100，下限 100；按下 KEY2 使其加 100，上限 1000。（人工验证）
  验收核对：UOS-04.2，agent:pi，2026-11-29。
- UOS-04.3 按下 WK_UP 在暂停与继续之间切换。（人工验证）
  验收核对：UOS-04.3，agent:pi，2026-11-29。
  核对说明：按键由人手触发，同时用 `tools/verify.sh` 同一方式读取 `s_ctrl`；
  观察到 `mode` 由 0 变 1 再变 2、`delay_ms` 依次为 500、400、600、700、`paused` 在 0 与 1 之间切换。
- UOS-04.4 PC0、PC1、PC4、PC5 配置为输入并使能内部上拉。
证据：[运行时自检](../../tools/verify.sh)。

### UOS-05 构建、烧写与自检可重复执行

状态：已验证。

- UOS-05.1 按 `docs/guides/build-and-flash.md` 的命令能从干净目录完成配置与编译，产物为 `.elf`、`.hex`、`.bin`。
- UOS-05.2 `flash` 与 `flash-ur` 两个目标都能把固件写入板子并校验通过。（人工验证）
  验收核对：UOS-05.2，agent:pi，2026-11-29。
- UOS-05.3 `tools/verify.sh` 在没有错误时退出码为 0，输出逐项给出实际寄存器值。

证据：[运行时自检](../../tools/verify.sh)。

### UOS-06 内核源码保持原样

状态：已验证。

换 CPU 只改移植层与板级，`uCOS-II/Source/` 不因为适配板子而修改。

- UOS-06.1 `uCOS-II/Source/` 与原始例程的差异只有编码从 GBK 转为 UTF-8，没有逻辑改动。（人工验证）
  验收核对：UOS-06.1，agent:pi，2026-11-29。
  核对说明：用 `git diff` 比对原始提交与移植提交，每个文件只有一行变化，且是注释里的编码产物。
- UOS-06.2 与 CPU 相关的代码只出现在 `uCOS-II/Ports/`、`board/`、`device/gpio/gpio_stm32.c` 和启动文件中。

证据：[静态检查](../../tools/check-static.sh)与[变更记录](../../CHANGELOG.md)。

### UOS-10 移植层保存浮点上下文

状态：已验证。

改用硬件浮点（`-mfloat-abi=hard -mfpu=fpv4-sp-d16`），移植层必须保存 VFP 的
callee-saved 寄存器，否则任务间的浮点值会互相污染。理由与代价见
[硬浮点决策](../decisions/hard-float-abi.md)。

- UOS-10.1 两个任务各自维护 8 个浮点状态，跨 `OSTimeDly` 往返后校验和为 0 失败（人工验证）。
  验收核对：UOS-10.1，agent:pi，2026-11-30。
- UOS-10.2 两个任务各跑满 1000 轮后自检标志为 1（人工验证）。
  验收核对：UOS-10.2，agent:pi，2026-11-30。
- UOS-10.3 两个任务的校验和互不相同，说明各自的浮点状态没有被对方覆盖（人工验证）。
  验收核对：UOS-10.3，agent:pi，2026-11-30。
- UOS-10.4 构建产物的 ABI 标注 `Tag_ABI_VFP_args: VFP registers`，PendSV 含
  `vstmdb/vldmia s16-s31`，`OSTaskStkInit` 为每个任务预留 16 字。
- UOS-10.5 把 `SPARK1_HARD_FLOAT` 置 OFF 能退回软件浮点构建，且移植层源码不变。

证据：[静态检查](../../tools/check-static.sh)（构建期）与
真板实测：浮点自检固件 `g_fpu_fail=0`、`g_fpu_pass=1`，两任务在 `OSTimeDly`
之间反复校验 float 状态 103003/103027 轮仍 0 失败（当时用的自检固件已随项目收尾删除）。
真板实测 2026-11-30，星火一号，ST-Link `066AFF3035`：烧 `fpu_context` 后 `g_fpu_fail = 0`、
`g_fpu_pass = 1`，两个任务分别跑 8013 / 8031 轮，静置 8 秒后到 103003 / 103027 轮仍为 0 失败；
两个任务校验和为 `2126512128` 与 `393216`，互不相同。烧回主固件后 `tools/verify.sh` 全过
（`OSRunning=1`、`OSTaskCtr=9`、LED 四种状态循环、设备 `initialized=1`），
`FPCCR = 0xC0000000` 说明 ASPEN/LSPEN 已置位。

## 质量需求

### UOS-07 运行时自检给出可核对的实际值

状态：已验证。

自检不能只报“通过”，要写出读到的寄存器或变量值，便于人判断结论是否成立。

- UOS-07.1 每项检查输出名称、实际值与期望值，失败项计入退出码。
- UOS-07.2 读取运行中目标时使用 `mode=HotPlug`，不复位板子；读数前不改变目标状态。

证据：[运行时自检](../../tools/verify.sh)。

## 当前边界

- 不提供单元测试；验证依赖构建、文档检查和接线板子的自检脚本。
- 不覆盖星火一号的 LCD、Flash、网络等其他板载外设。
