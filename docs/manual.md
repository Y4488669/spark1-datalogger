# 项目说明书：三传感器数据记录仪

核对：agent:pi，2026-12-05。

给第一次接手这个仓库的人看的整机说明：这东西是什么、分成哪几层、怎么启动、
数据怎么流动、内存花在哪、验证靠什么，以及要改功能时动哪几处。
需求条目与验收条件在[数据记录仪需求](requirements/datalogger.md)，本文不重复写验收。

## 这是什么

星火一号（STM32F407ZGTx，168 MHz，1 MB Flash / 192 KB RAM / 64 KB CCM）上的
uC/OS-II 固件。板载三颗 I²C 传感器持续采样，结果同时去三个地方：

1. **屏幕**：240×240 ST7789V3，四页界面实时显示数据与频谱；
2. **串口**：115200 的采集卡协议，PC 端可以零丢包收流；
3. **板载 Flash**：W25Q64（8 MB）上的掉电安全日志，事后可取回。

只有一个可执行目标 `spark1_datalogger`，一次构建产出一个 `.elf/.hex/.bin`。

| 指标 | 实测值 |
|---|---|
| 采样周期 | 5000 µs ±1（200 Hz 档），唤醒迟到 125~261 ns |
| 丢样 | 固件侧投递失败 0、消费侧断号 0、日志环丢弃 0 |
| 一页绘制 | 20.4 ms（推屏 16.7 + 图元 3.6） |
| FFT | 1024 点 2728 µs（无并发）/ 5461 µs（与采样并发） |
| 整屏填充 | 13382 µs（FSMC 硬件下限） |
| 日志 | 4 KB 块；擦 54 ms + 页写 1981 µs；8 MB 约 19 分钟全速数据 |
| CPU 占用 | 46%（软 I²C 100 kHz 采样约占 40%） |
| 代码 | `.c` 合计约 5.8 k 行（app 2459、device 1854、board 1420、core 83），头文件另约 2.9 k 行 |

## 软件分层

从下往上，**依赖只允许向上**，没有任何反向调用：

```mermaid
flowchart BT
  APP["app/<br/>采样 · 界面 · 协议 · 日志 · FFT"]
  BOARD["board/<br/>时钟 · 节拍 · 按键 · 设备实例表 · 串口 · LCD 总线"]
  DEVICE["device/<br/>gpio · led · i2c · spi · sensor · display · flash"]
  CORE["core/<br/>初始化引擎 · CRC32"]
  KERNEL["uCOS-II/<br/>内核 + Cortex-M4F 移植（含 FPU 上下文）"]
  VENDOR["vendor/<br/>ST HAL + CMSIS"]

  APP --> BOARD --> DEVICE --> CORE
  DEVICE --> VENDOR
  CORE --> KERNEL
  BOARD -.-> KERNEL
```

实线是"调用其接口"，虚线是"用它的服务"（`OSTimeDly`、`OSMutexPend`）。
`core/` 不认识任何具体设备——它只知道"有一条函数要在某个级别被调用"。

| 层 | 目录 | 干什么 | 只依赖 |
|---|---|---|---|
| 内核 | `uCOS-II/Source`、`uCOS-II/Ports` | uC/OS-II 2.9x + Cortex-M4F 移植（含 FPU 上下文保存） | — |
| 厂商 | `vendor/` | ST HAL 与 CMSIS，只保留用到的 `.c`（16 个） | — |
| 初始化引擎 | `core/` | `SYS_INIT()`/`DEVICE_DEFINE()` 的段排序与逐级执行；CRC32 | stdint |
| 设备 | `device/` | gpio / led / i2c / spi / sensor / display / flash 的驱动与统一接口 | core、HAL |
| 板级 | `board/` | 这块板子特有的东西：时钟、节拍、按键引脚、设备实例表、串口、LCD 总线 | device |
| 应用 | `app/` | 采样任务、四页界面、协议、日志、FFT、启动入口 | board、device |

"与板子无关"放 `device/`，"只有星火一号这样"放 `board/`。没有 `BSP/` 这一层。
新增外设看 [device 模块](../device/README.md)，它讲清了编译期注册、级别与优先级、
以及"注册写在文件末尾"的约定。

三层驱动的共同形状：`struct device` + `*_api` 函数表 + `device_is_ready()`/`device_get_api()`。
应用层只拿接口，不认识寄存器。

## 启动过程

`app/main.c` 只有 6 行有效代码：逐级跑完五个初始化级别，然后 `OSStart()`。
入口里没有任何一条具体初始化——顺序完全由各模块**注册时写的 (级别, 优先级)** 决定：

```c
for (enum init_level lv = INIT_LEVEL_EARLY; lv < INIT_LEVEL_COUNT; lv++) {
    (void)sys_init_run_level(lv);
}
OSStart();
```

```mermaid
flowchart LR
  PWR["上电<br/>Reset_Handler"] --> E["EARLY<br/>FPU · HAL 基础"]
  E --> K1["PRE_KERNEL_1<br/>时钟 168 MHz<br/>↓<br/>OSInit()  prio 5<br/>↓<br/>SysTick 节拍 prio 10<br/>↓<br/>串口 · GPIO · I²C · LCD 总线"]
  K1 --> K2["PRE_KERNEL_2<br/>SPI2 · 三颗传感器<br/>W25Q64 · LCD 屏"]
  K2 --> PK["POST_KERNEL<br/>（空）"]
  PK --> A["APPLICATION<br/>Sampler_Init 10<br/>Ui_Init 20<br/>log_store_init 30<br/>proto_init 40"]
  A --> S["OSStart()<br/>调度器接管"]
  S --> R["任务按优先级抢占运行"]
```

实际排出来的顺序（从 ELF 的 `.z_init_*` 段读出来的，与上图一一对应）：

| 级别 | 优先级 | 条目 | 注册在哪 |
|---|---|---|---|
| EARLY | 0 | `board_fpu_init`、`bsp_early_init` | `board/board.c` |
| PRE_KERNEL_1 | 0 | `bsp_clock_init`（168 MHz） | `board/board.c` |
| PRE_KERNEL_1 | 5 | **`os_kernel_init`（`OSInit()`）** | `app/os_glue.c` |
| PRE_KERNEL_1 | 10 | `bsp_tick_init`（`SysTick_Config`） | `board/board.c` |
| PRE_KERNEL_1 | 15 / 20 / 22 / 25 / 30 / 40 | 串口、GPIO、SPI2 引脚、LCD 总线、按键、I²C、LED | `board/uart.c`、`board/lcd.c`、`board/devices.c` |
| PRE_KERNEL_2 | 10 ~ 40 | ICM-20608、SPI2、AP3216C、W25Q64、AHT21、LCD 屏 | `board/devices.c` |
| POST_KERNEL | — | 空。留给"设备就绪但还不能建任务"的条目 | — |
| APPLICATION | 10 / 20 / 30 / 40 | `Sampler_Init`、`Ui_Init`、`log_store_init`、`proto_init` | `app/sampler.c`、`app/ui.c`、`app/log_store.c`、`app/proto.c` |

两条不显眼但重要的顺序：`OSInit()` 放在 `SysTick_Config()` **之前**（节拍一开，中断就开始
打 `OSTimeTick()`）；互斥量与任务创建放在 **APPLICATION**（`OSInit()` 之后）。

启动阶段调 `Delay_Ms()` 会退回 `HAL_Delay()` 忙等（`OSRunning == 0` 时由
`app/os_glue.c` 判断），任务态里才转成 `OSTimeDly()`。

## 任务与优先级

九条任务，数值全在 `app/app_cfg.h`。这张表是权威版本。

| 任务 | 优先级 | 栈（OS_STK） | 节奏 | 职责 |
|---|---|---|---|---|
| `Task_SampleFast` | 2 | 192 | 200 Hz | 一次突发读 ICM-20608 的 14 字节，投队列 + 落盘 |
| `Task_SampleMed` | 3 | 192 | 10 Hz | 逐寄存器读 AP3216C |
| `Task_SampleSlow` | 4 | 192 | 1 Hz | AHT21：触发 → 等 90 ms → 读；等待期间**不持** I²C2 锁 |
| `Task_Ui` | 5 | 192 | 25/10/2 Hz | 四页界面、频谱、`OSStatInit()` |
| `Task_Key` | 7 | 96 | 10 ms | 扫描四个键，消抖后写 32 位界面状态字 |
| `Task_SampleOut` | 8 | 384 | 50 ms | 抽空样本队列、发采集卡帧、每 500 ms 打印汇总 |
| `Task_Log` | 9 | 256 | 20 ms | 搬环 → 4 KB 块落盘；响应串口 `'D'` 导出 |
| `OS_TaskStat` | 62 | 128 | 内核 | 算 CPU 占用率，`OSStatRdy` 置位后可读 |
| `OS_TaskIdle` | 63 | 128 | 内核 | 空闲计数 |

栈合计 1760 字（7040 B）。另有一个 I²C 互斥量（PIP = 1 号），三个采样任务共用两条
软 I²C 总线。

三条设计约束：

- **慢操作只在最低优先级任务里做**。写 Flash（擦 54 ms）、串口导出都归 `Task_Log`；
  以前导出放在输出任务里，几秒钟抽不了队列就把 32 深的队列灌满。
- **生产者绝不阻塞**。队列满、环形缓冲满一律丢弃并计数（`g_samp_post_fail`、
  `g_log_ring_dropped`，串口发送满时记在 `board/uart.c` 的 `s_tx_dropped`），
  采样路径不等任何消费者。
- **采样用绝对截止时间**。周期由 DWT 周期计数推，不是"睡 5 ms 再看表"，
  所以周期抖动在 ±1 µs，累积误差为 0。

## 数据通路

```mermaid
flowchart TB
  I["ICM-20608<br/>0x68 · 200 Hz"]
  A1["AP3216C<br/>0x1E · 10 Hz"]
  A2["AHT21<br/>0x38 · 1 Hz"]
  SENSOR["sensor v1<br/>sample_fetch / channel_get"]
  Q[("样本队列<br/>32 深 ≈ 0.16 s")]
  OUT["Task_SampleOut<br/>prio 8 · 50 ms"]
  UART["串口环 2 KB<br/>TXE 中断排空"]
  PC["PC · dl_acquire.py"]
  RING[("日志环 8 KB")]
  LOG["Task_Log<br/>prio 9 · 20 ms"]
  FLASH[("W25Q64<br/>4 KB 块 · 块头最后写")]

  I --> SENSOR
  A1 --> SENSOR
  A2 --> SENSOR
  SENSOR --> Q
  Q --> OUT
  OUT -->|"采集卡帧"| UART --> PC
  OUT -->|"Log_Append"| RING
  RING --> LOG
  LOG --> FLASH
  PC -.->|"'D' 导出"| LOG
  FLASH -.->|"切片帧回传"| PC
```

三条规则写在箭头边上：生产者从不阻塞（队列满就丢并计数）；慢操作只在 prio 9 做；
导出期间暂停实时帧流，对端不收就整次收手。

界面走另一条路：`Task_Ui` 直接读传感器驱动的最新快照（`g_samp_*`、最近一帧样本），
不经过队列，所以界面慢不会拖累采样。频谱页把最近 1024 个 200 Hz 样本做 Hann 窗
+ radix-2 FFT，缓冲放在 CCM。

## 界面与按键

屏幕是唯一的人机输出，所以界面状态用**一个 32 位字**表达（页号、刷新率档位、
背光位、脏位），按键任务只改这个字，界面任务读它决定画什么——不加锁，
靠一次 32 位读写与临界区保证一致。

```mermaid
stateDiagram-v2
  state "环境页<br/>温湿度 / 光照 / 接近" as ENV
  state "振动页<br/>加速度 + 陀螺三轴" as VIB
  state "状态页<br/>采样率 · CPU · 日志块数" as STAT
  state "频谱页<br/>1024 点 FFT" as FFT

  [*] --> ENV
  ENV --> VIB: KEY2 RIGHT
  VIB --> STAT: KEY2 RIGHT
  STAT --> FFT: KEY2 RIGHT
  FFT --> ENV: KEY2 RIGHT
  ENV --> FFT: KEY0 LEFT
  FFT --> STAT: KEY0 LEFT
  STAT --> VIB: KEY0 LEFT
  VIB --> ENV: KEY0 LEFT
```

| 按键 | 引脚 | 行为 |
|---|---|---|
| KEY0 / LEFT | PC0 | 上一页（循环） |
| KEY2 / RIGHT | PC4 | 下一页（循环） |
| WK_UP / UP | PC5 | 刷新率加快：2 → 10 → 25 Hz |
| KEY1 / DOWN | PC1 | 刷新率变慢：25 → 10 → 2 Hz |

按键低电平有效，扫描周期 10 ms 并消抖。UP / DOWN 不切页；换档要整屏重画，
原因见[关键机制](#六个关键机制)里的"界面提速"。背光常亮——任何"一键把屏按灭"
的设计都会被误认为死机，实测被误认过两次。

## 内存地图

| 区 | 用量 | 大头 |
|---|---|---|
| Flash `.text` | 31.5 KB | 应用 + 驱动 + HAL + 内核 |
| `.data` | 16 B | 初始化过的全局变量 |
| `.bss` | 44.2 KB | 条带画布 7.5 KB、日志环 8 KB、日志块 4 KB、串口环 2 KB、各任务栈 7 KB |
| CCM（`.ccmram`） | 22.5 KB | FFT 的 `s_re`/`s_im`/`s_window`/`s_ring` 各 4 KB |

条带画布只 16 行高（`s_strip`，7680 B），推屏时一行一行发，不做整屏帧缓冲——
整屏 240×240×2 = 112.5 KB 放不下，也没必要。CCM 是内核**不用**的那块 RAM，
放 FFT 缓冲可以让它不与 DMA/主 RAM 争总线。

## 六个关键机制

**硬浮点**。全工程 `-mfloat-abi=hard -mfpu=fpv4-sp-d16`；移植层 PendSV 无条件保存
`S16-S31`，`OSTaskStkInit` 为每条任务预留 16 字并写好 `EXC_RETURN`（0xFFFFFFFD）。
编译选项与移植层是一对，只改一处会得到"能编译、一上板就崩"的固件。
任务代码里不用 `double`——`fpv4-sp-d16` 只有单精度。见[硬浮点决策](decisions/hard-float-abi.md)。

**注册式初始化**。链接器段 `.z_init_<级别>_P_<优先级>_SUB_<子优先级>_<条目名>`，
段名末尾带条目名，保证同优先级也按名字定序（曾经因为缺这个，`i2c2`/`i2c3` 反序）。
见[设备框架决策](decisions/device-framework.md)、[初始化段决策](decisions/init-entry-sections.md)。

**软 I²C**。两条位翻转总线（PF1/PF0 与 PE0/PE1，100 kHz），开漏 + 上拉，
每个电平变化都用 DWT 周期计数忙等出时序，因此能直接读回 SDA 做应答检测。
代价写在明面上：200 Hz 每帧 14 字节，约占 40% CPU，是界面与 FFT 的主要竞争者；
提到 400 kHz 能降到约 10%，还没做。

**DWT 做时间基准**。采样截止时间和样本时间戳都用 DWT 周期计数，不用
`OSTimeGet()`（1 ms 粒度太粗）。时间戳对外是 48 位单调微秒——32 位计数 25.6 秒回绕，
接收端分不清"回绕"与"落后"。

**掉电安全日志**。4 KB 一个块，16 字节头（magic、seq、len、crc32）**最后写**。
断电时该块判无效，重启扫描全部块头（2048 块约 60 ms）找最大 seq，从下一块续写；
代价最多丢一块（≈0.6 秒的数据）。环形覆盖，写满回到 0 号块。

**界面提速**。只刷有变化的区间；条带画布直接存"线上字节序"（高字节在前），
推屏退化成纯字节拷贝——`display_write` 每像素取数 + 两次移位，同样面积慢 4 倍。
诚实的代价：换档那种整页变化必须整屏重画，早期只刷动态区间导致标题栏 Hz 不更新。

## 对外接口

**串口** 115200 8N1，`/dev/ttyACM0`（ST-Link VCP）。帧格式：

```
A5 5A | type(1) | len(2, 小端) | payload(len) | crc32(4, 小端)
```

CRC32 覆盖 `type + len + payload`。三种帧：

| type | 内容 | 用途 |
|---|---|---|
| 0x01 | 样本 26 字节：t_us 低 32 位、t_us 高 16 位、来源、序号、q0、4×int32 通道值 | 200/10/1 Hz 实时流 |
| 0x02 | ASCII 文本 | 状态/调试 |
| 0x10 | 块号 2 + 偏移 2 + 长度 2 + 数据（≤512） | 日志导出切片 |

**上位机**（都在 `tools/`）：

| 脚本 | 作用 |
|---|---|
| `dl_acquire.py` | 收实时流，按帧解析、校验 CRC、统计丢帧与速率 |
| `log_dump.py` | 发 `'D'`、收日志切片、拼回块文件 |
| `verify-acquire.py` | 采集卡端到端验收（速率、CRC、丢帧） |
| `verify-log.sh` | 记录 + 导出的端到端验收 |

**串口命令**：只有 `'D'`（导出日志）。放在 `Task_Log` 里执行，导出期间暂停实时帧流
与落盘；对端 1 秒不腾出空间就整次收手（`g_log_dump_aborted`）。

## 验证矩阵

所有脚本都只读**主固件**的 RAM（`STM32_Programmer_CLI -c port=SWD mode=HotPlug`，
不复位目标）或串口，读的是 ELF 里的符号地址，所以烧的固件必须与传入的 ELF 一致。

| 脚本 | 检查 | 需要板子 |
|---|---|---|
| `verify.sh` | 内核运行、时钟、任务数、初始化段、设备就绪、界面刷新 | 是 |
| `verify-sampler.sh` | 200/10/1 Hz 速率、周期抖动、投递失败、断号、I²C 错误 | 是 |
| `verify-ui.sh` | 页状态机、档位、整屏重画、绘制耗时 | 是 |
| `verify-fft.sh` | 自检峰值频率/幅度、并发耗时 | 是 |
| `verify-log.sh` | 落盘块数、CRC、导出回读 | 是（串口） |
| `verify-acquire.py` | 采集卡速率、帧 CRC、固件侧零丢样 | 是（串口） |
| `check-static.sh` | 源码级：引脚极性、时序参数、协议常量、反汇编核对 FPU | 否 |

`python3 scripts/wiki/wiki.py verify --root .` 跑登记过的三项（`check` / `build` / `static`）。
30 条需求、135 条验收、0 条 untested。

## 能力边界

- **软 I²C 100 kHz**：采样已占 40% CPU，提到 400 kHz 能把界面与 FFT 都放宽，尚未做。
- **日志容量**：8 MB 在 200 Hz 全速下约 19 分钟；要更久就降低落盘频率（50 Hz 约 1 小时）。
- **串口导出**：115200 下 512 字节约 45 ms，8 MB 全导要二十多分钟；没有压缩。
- **界面**：一页 20 ms 是当前上限，最高档 25 Hz；要 30 帧/秒得再做更细的脏矩形。
- **加速度零偏**：未标定，静止读数偏低约 2%（978~984 mg），标定代码留着没移植。
- **观感与手感**：屏幕细节和按键手感需要人确认，脚本只能证明"在刷新、状态在变"。

## 要改功能时动哪几处

| 目标 | 改动位置 |
|---|---|
| 加一颗 I²C 传感器 | ① `device/sensor/<型号>.c` 实现 v1 接口（`sample_fetch` + `channel_get`）；② `board/devices.c` 加 config、实例、`DEVICE_DEFINE`（PRE_KERNEL_2）；③ `app/sampler.c` 加采样任务或并入现有任务；④ `app/app_cfg.h` 加优先级与栈；⑤ `tools/check-static.sh` 补验收；⑥ 更新需求与本文 |
| 改引脚或有效电平 | 只改 `board/devices.c`（引脚与极性）与 `board/key.h`（按键）。驱动与调用处不含极性 |
| 改采样周期 | `app/app_cfg.h` 的 `SAMPLE_*_PERIOD_US`；确认队列深度还够（深度 ≥ 周期比 × 消费者周期） |
| 改任务优先级 | `app/app_cfg.h`。先看 `app/sampler.c` 开头的编译期检查，那里会挡住 PIP 违规 |
| 换屏幕 | `board/lcd.c`（总线）与 `device/display/st7789v.c`（初始化序列）；画布与字体在 `device/display/gfx.c` |
| 改启动顺序 | 改对应文件末尾注册的 (级别, 优先级)，不要在 `main()` 里加调用 |

## 文档地图

| 想知道 | 读 |
|---|---|
| 需求条目与验收条件 | [数据记录仪需求](requirements/datalogger.md)、[设备框架需求](requirements/device-framework.md) |
| 开发流程、提交与验证要求 | [开发规范](standards/development.md) |
| 构建、烧写、跑验证 | [构建与烧写](guides/build-and-flash.md) |
| 跑不起来 / 卡住 / 数据不对 | [排障手册](guides/troubleshooting.md)（19 条实测踩坑） |
| 为什么这样设计 | `docs/decisions/` 下六篇决策记录 |
| 进度与后续优化项 | [开发入口](../dev/INDEX.md)、`dev/plans/datalogger.md` |
