# 星火一号 uC/OS-II LED 例程

把野火 **STM32F103（Cortex-M3）** 的 uC/OS-II 单任务 LED 例程，移植到
**星火一号 STM32F407ZGTx（Cortex-M4）** 上，构建系统改用 **CMake + Ninja + arm-none-eabi-gcc**。

LED 效果由 4 个板载按键控制（见第 7 节）。默认：红(PF12) → 蓝(PF11) → 红蓝同亮 → 全灭，各 500ms，循环。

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
| 按键 | **低电平有效**（一端 GND，另一端 10K 上拉）：PC0=KEY0(LEFT)、PC1=KEY1(DOWN)、PC4=KEY2(RIGHT)、PC5=WK_UP(UP) |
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
├── tools/verify.sh             # 运行时自检（HotPlug 读寄存器/变量，已实机验证）
├── tests/bringup_led.c         # 对照固件：纯 HAL 点灯，排查用
├── CMakePresets.json           # Debug / Release / flash 预设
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
cmake --build --preset flash            # STM32_Programmer_CLI + ST-Link（普通连接）
cmake --build --preset flash-ur         # connect-under-reset（程序跑飞 / SWD 连不上时用）
cmake --build build/Debug --target probe       # 只读芯片信息，确认 SWD 通不通
cmake --build build/Debug --target flash-bringup  # 烧对照固件（纯 HAL 点灯，不跑 uC/OS-II）
```

或者手动：

```bash
STM32_Programmer_CLI -c port=SWD -w build/Debug/spark1_ucos_ii_led.hex -v -rst
```

## 5. 运行时自检（已实机验证通过）

```bash
./tools/verify.sh build/Debug/spark1_ucos_ii_led.elf
```

这个脚本**不复位目标**，直接挂到运行中的核上读寄存器/变量，实机输出：

```
--- 时钟 / 节拍 ---
  VTOR          0x08000000          (SystemInit 已执行)
  RCC->CFGR     SW=2 SWS=2 PPRE1=5 PPRE2=4   → SYSCLK=PLL, APB1=/4, APB2=/2
  SystemCoreClock  168000000 Hz
  SysTick->LOAD    167999           → 168MHz/1000 = 1kHz 节拍
--- LED GPIO ---
  RCC->AHB1ENR  GPIOFEN=1           → GPIOF 时钟已开
  GPIOF->MODER  PF11/PF12 = 输出模式
--- uC/OS-II ---
  OSRunning     1
  OSTaskCtr     3                   → 空闲 + 统计 + LED
  OSIdleCtr     递增                → 空闲任务在跑（调度/上下文切换正常）
  OSStatRdy     1                   → OSStatInit 已完成（任务真的执行了）
  OSCPUUsage    1 %
  Task_LED.OSTCBDly  递减到 0 再重新装载 500
--- LED ---
  ODR 在 0x0800(红亮) / 0x1000(蓝亮) / 0x0000(双亮) / 0x1800(全灭) 间切换
```

另外实测：不碰调试器睡 5 秒，`OSTime` 走了 5036 ticks → **实测节拍 ≈ 1007Hz**，
证明 `OSTimeDlyHMSM(0,0,0,500)` 是真实的 500ms。

## 6. 踩过的坑（ST-Link 调试 + uC/OS-II API）

1. **`STM32_Programmer_CLI -c port=SWD` 默认会先复位再 halt。**
   用它读变量会读到「刚复位、`.bss` 还没清」的**上次运行残留 RAM**，看起来像程序在跑、
   但 `VTOR=0`、`RCC->CFGR=0`（还在 HSI 16MHz）、GPIO 全没配置 —— 纯属假象。
   **要观察运行中的目标必须加 `mode=HotPlug`**。
2. **ST-Link 掉链路**：连续快速 connect/disconnect 后，ST-Link 会报
   `Error: Unable to get core ID` / `DEV_UNKNOWN_MCU_TARGET`（DP IDCODE 都读不出来）。
   软件层手段（`mode=UR`、降频、USB 层 ioctl reset）都无效，**拔插 ST-Link 的 USB 即可恢复**。
   这不是固件的问题，固件本身没有碰 SWD 引脚、也没进低功耗。
3. **`OSMutexCreate()` 必须在 `OSInit()` 之后**：它从 `OSEventFreeList` 取 ECB，
   而这条空闲链是 `OSInit()` 建的。顺序写反（先建互斥量）会返回 `OS_ERR_PEVENT_NULL`，
   程序在建任务之前就卡死，OS 永远不会启动（现象：`OSRunning=0`、LED 全灭）。
4. **互斥量的 PIP 必须比所有用它的任务优先级都高（数值更小）**（本工程 `CTRL_MUTEX_PRIO=3`，
   任务用 4/5）。否则 `OSMutexPend()` 里 `if (OSTCBCur->OSTCBPrio <= pip)` 成立，
   **它会先把锁交出去、却返回 `OS_ERR_PIP_LOWER`**；调用者若只判断 `err == OS_ERR_NONE`
   就不会 `Post`，锁永久泄漏 → 任务下一轮自己把自己堵死。
   实测症状：任务 TCB 的 `OSTCBStat = 0x10`(OS_STAT_MUTEX)，而互斥量 `OSEventPtr`
   指向它自己的 TCB（`OSEventCnt = pip<<8 | 自己优先级`）。`app.c` 里有编译期检查 + 兜底 Post。
5. **`ST-LINK_gdbserver` 7.14 在这块板子的老 ST-Link 固件（V2J45M30）上报
   `Target unknown MCU target`**，连不上；但 `STM32_Programmer_CLI` 正常。
   所以本工程的自检/烧写用 CLI，不依赖 GDB Server。想用 GDB 调试可先升级 ST-Link 固件。
6. **ARM EABI 默认 `-fshort-enums`**，共享结构体里的 `enum` 只占 1 字节。
   用调试器解析 `struct { enum mode; uint16_t delay; uint8_t paused; }` 时
   偏移是 0 / 2 / 4，不是 0 / 4 / 6。

---

---

## 7. 按键控制（两个任务 + 互斥量）

| 按键 | 引脚 | 功能 |
|---|---|---|
| KEY0 (LEFT)  | PC0 | **切换 LED 模式**：0 流水(默认) → 1 红闪 → 2 蓝闪 → 3 红蓝交替 → 4 SOS 摩尔斯码 |
| KEY1 (DOWN)  | PC1 | **加快**：`delay_ms` -100（最小 100ms）|
| KEY2 (RIGHT) | PC4 | **变慢**：`delay_ms` +100（最大 1000ms）|
| WK_UP (UP)   | PC5 | **暂停 / 继续**（暂停时两灯全灭）|

任务划分：

```
Task_KEY  (prio 5)  每 10ms 扫一次按键 → 消抖(20ms) → 改共享控制块 s_ctrl
Task_LED  (prio 4)  读 s_ctrl 快照 → 按模式输出 LED → OSTimeDly(delay_ms)
        两者通过互斥量 s_ctrl_mutex 互斥访问 s_ctrl
stat 任务 (prio 62) 算 CPU 占用率
idle 任务 (prio 63) OSIdleCtr++
```

实现要点：

- **按键驱动是非阻塞的**：`KEY_Scan()` 自己不延时，由 KEY 任务按固定周期调用，
  消抖靠计数（连续 2 次一致才认），所以 KEY 任务能正常 `OSTimeDly` 让出 CPU。
- **只在按下沿产生事件**，长按不会连续触发。
- **共享数据用 OSMutex 保护**，LED 任务采用「快照读」：一次性拷出整块再释放锁，
  持锁时间极短，不影响按键响应。
- LED 任务在暂停时用 50ms 短延时轮询，保证能及时恢复。

实机验证（按键 + 读控制块 `s_ctrl`）：

```
时间  KEY0 KEY1 KEY2 UP    mode delay  paused      ← 1=松开 0=按下
11s   1    1    1    1      0    500   0
12s   1    0    1    1      1    400   0     ← 按 KEY0 切模式，按 KEY1 加快
13s   1    1    1    1      1    600   0     ← 按 KEY2 变慢
15s   1    1    1    1      1    600   1     ← 按 WK_UP 暂停
17s   1    1    1    1      2    500   0     ← 按 KEY0 切模式（自动退出暂停）
19s   1    1    1    1      2    500   0     ← 再按 WK_UP 继续
```

---

## 8. 相对原例程（F103 + Keil）改了什么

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

## 9. 常见二次开发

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

## 10. 许可

- uC/OS-II 内核：Micrium（原例程自带，仅学习使用）
- ST HAL / CMSIS：BSD-3-Clause（STMicroelectronics）
- 板级与应用代码：本工程
