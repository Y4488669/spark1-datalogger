# 决策：改用硬件浮点，移植层保存 S16-S31

状态：当前有效。范围：全工程编译选项与 `uCOS-II/Ports/`。对应需求：UOS-10。
替代：[不使用硬件浮点](soft-float-abi.md)。

## 问题与约束

[软浮点决策](soft-float-abi.md) 当初的选择是"全工程 `-mfloat-abi=soft`"：
因为 Micrium 的 Cortex-M3/M4 通用移植层只保存 R4-R11，不保存 FPU 的 S16-S31，
任务里一旦有浮点值跨越上下文切换就会互相污染。

那份决策里同时写明了退出条件：**换用保存 FPU 现场的移植层**。现在触发了这个条件——
自己的项目要复现 `spark1_datalogger`（Zephyr 侧 `CONFIG_FPU=y`、1024 点浮点 FFT、
200 Hz 采样）。软浮点在 FFT 上的开销不可接受，而硬浮点是 STM32F407 的既有硬件能力。

约束：不动 `uCOS-II/Source/`；保留退回软件浮点的能力，便于隔离移植层问题；
不引入新的依赖。

## 决定与理由

**编译选项改为 `-mfloat-abi=hard -mfpu=fpv4-sp-d16`**，移植层保存浮点上下文。

具体做法（与 FreeRTOS ARM_CM4F / Zephyr `swap_helper.S` 的思路一致）：

1. **只保存 S16-S31**。S0-S15 与 FPSCR 是 caller-saved，硬件在异常入栈时按
   `FPCCR.ASPEN/LSPEN` 自动压栈（懒惰压栈），不需要软件干预。
2. **EXC_RETURN 存进每个任务自己的软件帧**。浮点任务与非浮点任务的硬件帧长度不同
   （8 字 vs 26 字），只有各自的 EXC_RETURN 说清楚该恢复多少。原来那版移植层靠
   "所有任务帧一样长"这个假设，加了浮点后不再成立。
3. **软件帧固定 26 字、无条件保存 S16-S31**。不做 `EXC_RETURN.FTYPE` 分支判断。
   分支要求"在还不知道 incoming 任务帧里有没有 S16-S31 区"的前提下先定位 R4-R11，
   写错了在构建阶段完全看不出来，只在硬件上崩。固定布局没有分支，代价是每任务多
   64 字节栈、每次切换多 16 次 VFP 存取（实测约 100 ns @168 MHz，对 200 Hz 采样可忽略）。
4. **软件帧加一个对齐字**，保持 8 字节栈对齐（AAPCS 要求）。软浮点那版是 8+8=16 字
   天然对齐；加了 EXC_RETURN 后变成奇数个字，必须补一个。
5. **`board/board.c` 在 `EARLY` 级显式使能 FPU**：置 `CPACR` 的 CP10/CP11 全访问，
   并显式打开 `FPCCR.ASPEN|LSPEN`，不依赖启动文件是否已经把 FPU 打开。
6. **保留 `-DSPARK1_HARD_FLOAT=OFF`**，退回软件浮点。两个模式共用同一份移植层源码，
   靠编译器预定义宏 `__ARM_FP` 区分，便于把"移植层问题"和"浮点问题"分开排查。

任务栈布局（低地址在上，与 `os_cpu_a.S` 顶部注释一致）：

```
[ R4-R11 : 8 字 ]      软件保存
[ EXC_RETURN : 1 字 ]  该任务自己的 EXC_RETURN
[ 对齐字 : 1 字 ]
[ S16-S31 : 16 字 ]    软件保存
---- 硬件异常帧 ----
[ R0 R1 R2 R3 R12 LR PC xPSR : 8 字 ]
[ S0-S15 + FPSCR + 保留 : 18 字 ]   仅当该任务用过浮点（EXC_RETURN.FTYPE=0）
```

## 影响与退出条件

收益：FFT 与传感器的浮点运算走硬件，`spark1_datalogger` 的频谱页才有可行的时间预算；
同时消除"任务里不小心写了 float 就随机崩"这类隐患。

代价与限制：

- 每个任务多 64 字节栈（S16-S31）＋ 每个任务栈帧从 16 字涨到 34 字；
- 每次上下文切换多 16 次 VFP 存取；
- `-mfpu=fpv4-sp-d16` 只有单精度，任务里用 `double` 会走软件模拟且**破坏 8 字节对齐假设**，
  所以约定：任务代码里不用 `double`；
- 硬浮点构建的固件不能和软浮点库混链，切换模式必须重新配置构建目录。

**验证方式。** 构建期能证明的（ABI 标注、PendSV 里确有 `vstmdb/vldmia s16-s31`、
`OSTaskStkInit` 预留 16 字）由 `tools/check-static.sh` 检查；
切换正确性由 `samples/fpu_context/` 固件 + `tools/verify-fpu.sh` 在真板上证明：
两个任务各维护 8 个 float 状态，跨 `OSTimeDly` 往返后校验和必须回到初值。

**退出条件。** 若将来内核版本或移植层换成不保存 FPU 的版本，或在 `double` 上遇到对齐问题，
把 `SPARK1_HARD_FLOAT` 置 OFF 即可退回，但那时 FFT 需要改为定点实现。

## 现行约束与入口

- 编译选项：`cmake/arm-none-eabi.cmake`（`SPARK1_HARD_FLOAT`）
- 移植层：`uCOS-II/Ports/os_cpu_a.S`（PendSV）、`uCOS-II/Ports/os_cpu_c.c`（`OSTaskStkInit`）
- FPU 使能：`board/board.c` 的 `board_fpu_init()`（`EARLY` 级）
- 验证：`tools/check-static.sh`（构建期）、`samples/fpu_context/` + `tools/verify-fpu.sh`（真板）
- 需求：[UOS-10 硬浮点上下文](../requirements/uos-led-demo.md)
- 被替代的记录：[不使用硬件浮点](soft-float-abi.md)
