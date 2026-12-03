# 决策：移植层重写为 GNU as，向量表用弱符号接管

状态：当前有效。范围：`uCOS-II/Ports/` 与启动文件的配合。

## 问题与约束

原始例程的移植层是 Keil/IAR 的 `os_cpu_a.asm`（ARM 汇编语法），本工程用
`arm-none-eabi-gcc` + GNU as 构建，语法不兼容。同时 Cortex-M4 的向量表在启动文件里
引用了 `PendSV_Handler`，而 uC/OS-II 的上下文切换发生在 `OS_CPU_PendSVHandler` 中。
约束是启动文件 `vendor/stm32/CMSIS/Device/Source/startup_stm32f407xx.s` 来自 ST 官方包，
应尽量不改，便于以后随 HAL 一起升级。

## 决定与理由

**移植层逐条翻译成 GNU as**（`os_cpu_a.S`），逻辑与 Micrium 原版一一对应：
`OS_CPU_SR_Save` 与 `OS_CPU_SR_Restore` 保存恢复 `PRIMASK`，`OSStartHighRdy` 设 PendSV
最低优先级并把 PSP 清 0，`OSCtxSw` 与 `OSIntCtxSw` 置位 PendSV，PendSV 中保存恢复 R4-R11。

**向量表通过弱符号接管**：启动文件里的 `PendSV_Handler` 是 `[WEAK]` 声明，
`os_cpu_a.S` 用 `.thumb_set PendSV_Handler, OS_CPU_PendSVHandler` 给出强定义，
链接时替换掉弱符号，启动文件一个字都不用改。

替代方案是在启动文件里把向量表第 14 项直接改成 `OS_CPU_PendSVHandler`。
不选它是因为那样每次替换 ST 的启动文件都要重新改一遍，而且改动容易被后续升级覆盖。
弱符号接管由链接器保证，改完启动文件仍然是原版。

## 影响与退出条件

收益是启动文件保持原样，移植层自成一体；`objdump` 可以验证向量表第 14 项确实指向
`OS_CPU_PendSVHandler`，第 15 项指向 `SysTick_Handler`。

限制是同一份移植层不能同时支持需要不同 PendSV 入口的其它内核；
若以后引入第二个 RTOS 或用 MPU 版本，需要改成在启动文件里显式列出各自的处理函数。

换内核版本或换 ST 启动文件包时，重新确认两点：新的启动文件里 `PendSV_Handler` 仍是弱符号；
新的移植层入口名仍是 `OS_CPU_PendSVHandler`。任一条不成立就改用显式修改向量表。

## 现行约束与入口

- 移植层：`uCOS-II/Ports/os_cpu_a.S`
- 启动文件：`vendor/stm32/CMSIS/Device/Source/startup_stm32f407xx.s`
- 需求：[UOS-01 在星火一号板上运行 uC/OS-II 多任务调度](../requirements/uos-led-demo.md#uos-01-在星火一号板上运行-ucos-ii-多任务调度)
- 设计说明：[项目概述](../overview.md#上下文切换与向量表)
