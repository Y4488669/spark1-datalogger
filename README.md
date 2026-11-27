# 星火一号 uC/OS-II LED 例程

把野火 **STM32F103（Cortex-M3）** 的 uC/OS-II 单任务 LED 例程，移植到
**星火一号 STM32F407ZGTx（Cortex-M4）** 上，构建系统改用 **CMake + Ninja + arm-none-eabi-gcc**。

LED 效果：红(PF12) → 蓝(PF11) → 红蓝同亮 → 全灭，各 500ms，循环。

---

## 1. 硬件信息

| 项目 | 参数 |
|---|---|
| 主控 | STM32F407ZGTx，Cortex-M4 |
| 主频 | 168MHz（HSE 8MHz，PLL: M=4, N=168, P=2）|
| 总线 | AHB 168MHz / APB1 42MHz / APB2 84MHz |
| Flash | 1024 KB @ `0x08000000` |
| SRAM | 128 KB @ `0x20000000`（另有 64KB CCM @ `0x10000000`，本工程未用）|
| RGB LED | 共阳，**低电平点亮**：PF12 = 红，PF11 = 蓝（见《星火1号用户手册》2.1 节）|
| 调试口 | 板载 ST-Link（SWD）|

> 参考：`SDK/sdk-bsp-stm32f407-spark/projects/02_basic_led_blink`、
> `SDK/.../board/board.c::SystemClock_Config()`、`board/linker_scripts/link.lds`

---

## 2. 目录结构

```
.
├── CMakeLists.txt              # 构建脚本（唯一入口）
├── cmake/arm-none-eabi.cmake   # 交叉编译工具链文件
├── STM32F407ZGTx_FLASH.ld      # 链接脚本（1MB Flash / 128KB RAM）
│
├── USER/
│   ├── main.c                  # 入口：BSP_Init -> OSInit -> 建任务 -> OSStart
│   ├── stm32f4xx_it.c          # SysTick_Handler -> uC/OS-II 节拍
│   └── includes.h              # 头文件汇总
├── BSP/
│   ├── bsp.c/.h                # BSP_Init / SysTick_init / Error_Handler
│   ├── clock.c/.h              # 系统时钟 168MHz
│   ├── led.c/.h                # 板载 RGB LED 驱动（PF12/PF11）
│   └── stm32f4xx_hal_conf.h    # 精简 HAL 配置
├── APP/
│   ├── app.c/.h                # Task_LED 任务
│   ├── app_cfg.h               # 任务优先级 / 栈大小
│   └── os_cfg.h                # uC/OS-II 配置
├── uCOS-II/
│   ├── Source/                 # 内核源码（Micrium，与平台无关，未改动）
│   └── Ports/
│       ├── os_cpu_a.S          # ★ Cortex-M4 移植层，GAS 语法（由 Keil .asm 转换）
│       ├── os_cpu_c.c          # 任务栈初始化与钩子函数
│       ├── os_cpu.h
│       └── os_dbg.c
└── Drivers/                    # ST 官方 CMSIS + HAL（取自板子 SDK）
    ├── CMSIS/Include/          # core_cm4.h 等
    ├── CMSIS/Device/           # stm32f407xx.h、system_stm32f4xx.c、启动文件
    └── STM32F4xx_HAL_Driver/   # 只保留 RCC/GPIO/CORTEX/PWR/FLASH/DMA/EXTI
```

---

## 3. 构建

依赖：`cmake >= 3.20`、`ninja`、`arm-none-eabi-gcc`（本项目用 STM32CubeCLT 1.22 的 GCC 14.3 验证）。

```bash
cmake -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/arm-none-eabi.cmake
cmake --build build
```

产物在 `build/`：

```
build/spark1_ucos_ii_led.elf
build/spark1_ucos_ii_led.hex
build/spark1_ucos_ii_led.bin
build/spark1_ucos_ii_led.map
```

如果 `arm-none-eabi-gcc` 不在 PATH 里：

```bash
cmake -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/arm-none-eabi.cmake \
      -DARM_TOOLCHAIN_DIR=/opt/st/stm32cubeclt_1.22.0/GNU-tools-for-STM32/bin
```

当前占用：FLASH ≈ 7.5KB，RAM ≈ 5KB。

## 4. 烧写

```bash
cmake --build build --target flash          # STM32_Programmer_CLI + ST-Link
cmake --build build --target flash-openocd  # 若装了 openocd
```

或者手动：

```bash
STM32_Programmer_CLI -c port=SWD -w build/spark1_ucos_ii_led.hex -v -rst
```

---

## 5. 相对原例程（F103 + Keil）改了什么

| 项目 | 原来（F103） | 现在（F407） |
|---|---|---|
| 内核 | Cortex-M3 72MHz | Cortex-M4 168MHz |
| 外设库 | ST 标准外设库 SPL 3.0.0（`FWlib/`） | ST HAL（`Drivers/STM32F4xx_HAL_Driver`） |
| 启动/CMSIS | `startup_stm32f10x_hd.s`、`system_stm32f10x.c` | `startup_stm32f407xx.s`(GCC)、`system_stm32f4xx.c` |
| 时钟 | `SystemInit()` 里配 72MHz | `BSP/clock.c::SystemClock_Config()` 配 168MHz |
| LED 引脚 | PC3/PC4/PC5 三个独立 LED | PF12 红 / PF11 蓝（板载 RGB） |
| 移植层 | `os_cpu_a.asm`（Keil ARM 语法） | `os_cpu_a.S`（GNU as 语法，逻辑完全一致） |
| 时钟节拍 | SysTick 1ms | 不变，SysTick 1ms（`OS_TICKS_PER_SEC=1000`） |
| 构建 | Keil MDK 工程 | CMake + Ninja + GCC |
| 源文件编码 | GBK | UTF-8 |

uC/OS-II 内核（`uCOS-II/Source/`）**一行没改**，只换了移植层和板级代码，这正是 uC/OS-II 可移植性的体现：
内核 C 代码不碰硬件，与 CPU 相关的只有 `os_cpu.h` / `os_cpu_c.c` / `os_cpu_a.S`。

### 移植层要点

1. **`os_cpu_a.S` 是照着原 `os_cpu_a.asm` 逐条翻译的**：`PRIMASK` 保存/恢复、`OSStartHighRdy`、
   `OSCtxSw`/`OSIntCtxSw` 触发 PendSV、PendSV 里保存/恢复 R4-R11。逻辑完全没变。
2. **向量表对接**：`startup_stm32f407xx.s` 里 `PendSV_Handler` 是 weak 符号，
   `os_cpu_a.S` 用 `.thumb_set PendSV_Handler, OS_CPU_PendSVHandler` 给出强定义，
   所以启动文件不用改（已用 `objdump` 确认向量表第 14 项 = `OS_CPU_PendSVHandler`）。
3. **SysTick**：`SysTick_Config(SystemCoreClock/OS_TICKS_PER_SEC)` 会把中断优先级设为**最低**，
   保证 PendSV（同样最低优先级）不会被节拍中断抢占。`USER/stm32f4xx_it.c` 里
   `OSIntEnter() → OSTimeTick() → OSIntExit()` 的顺序不能变。
4. **FPU 不用**：本移植层是 CM3/M4 通用版本，只保存 R4-R11，**不保存 FPU 的 S16-S31**。
   因此工具链固定 `-mfloat-abi=soft`，保证任何任务都不会有 VFP 寄存器跨越上下文切换
   （已用 `objdump` 确认整个固件里没有任何 VFP 指令）。
   若以后想用硬件浮点，需要换成带 FPU 保存的 CM4F 移植层。

---

## 6. 常见二次开发

- **加任务**：在 `APP/` 里写 `void Task_XXX(void *p_arg)`（`while(1)` + 必须调用 `OSTimeDly`/等信号量），
  在 `app_cfg.h` 加优先级和栈大小宏，在 `main.c` 里 `OSTaskCreate()`。
  注意优先级数字越小越高，不要用 63（`OS_LOWEST_PRIO`，统计任务占 62）。
- **加串口打印**：在 `BSP/stm32f4xx_hal_conf.h` 打开 `HAL_UART_MODULE_ENABLED`，
  把 `Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_uart.c` 加进 `CMakeLists.txt` 的
  `DRIVER_SOURCES`，然后在 BSP 里初始化 USART 并 `printf` 重定向（`_write`）。
- **要 CPU 使用率**：`os_cfg.h` 里 `OS_TASK_STAT_EN=1`，`Task_LED` 开头已调用 `OSStatInit()`，
  之后可读 `OSCPUUsage`。
- **用 CCM 内存**：链接脚本里预留了 `CCMRAM` 区域，变量加
  `__attribute__((section(".ccmram")))`（注意 CCM 不能被 DMA 访问）。

---

## 7. 许可

- uC/OS-II 内核：Micrium（原例程自带，仅学习使用）
- ST HAL / CMSIS：BSD-3-Clause（STMicroelectronics）
- 板级与应用代码：本工程
