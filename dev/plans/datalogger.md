# 计划：在 uC/OS-II 上复现 datalogger

状态：执行中。
覆盖需求：DL-01、DL-02、DL-03。

后续阶段（下表步骤 4 起）尚无需求条目，开工时按 `docs/standards/development.md`
先补对应 DL 条目再实现，不引用未定义的编号。

## 目标

把 Zephyr 侧的 `spark1_datalogger`（三传感器记录仪）在 uC/OS-II + 本仓库设备框架上复现。
Zephyr 侧的实测数据作为验收基准，不另立标准。

## 已完成

### 步骤 1：串口与日志（DL-01）

- `vendor` 补 `stm32f4xx_hal_uart.c`，`board/stm32f4xx_hal_conf.h` 打开 `HAL_UART_MODULE_ENABLED`
- `board/uart.c/.h`：USART1（PA9/PA10，115200），中断 + 2 KB 环形缓冲，自带精简 `Log_Printf`
- `SYS_INIT(UART_Init, PRE_KERNEL_1, 15)`

满足 DL-01.1 ~ DL-01.4。真板验证：连续 14 轮打印稳定。

踩坑：`HAL_UART_Transmit_IT()` 只保存指针，中断里才读数据——不能传栈上局部变量
（表现为整条串口输出乱码）；另外"启动下一字节"必须先判 `s_tx_busy` 再取数据，
否则 HAL 返回 `HAL_BUSY` 时那一个字节已被取出，直接丢失。

### 步骤 2：软 I²C（DL-02）

- `device/i2c/i2c.h` + `i2c.c`：通用事务（`i2c_reg_*`、`i2c_burst_read`、`i2c_probe`、`i2c_scan`）
- `device/i2c/i2c_gpio.{h,c}`：位翻转驱动，开漏 + 上拉，DWT 忙等半周期
- `device/gpio/gpio.h` 新增 `GPIO_OPEN_DRAIN` 标志，STM32 驱动映射到 `GPIO_MODE_OUTPUT_OD`
- `board/devices.c` 新增 `dev_gpioe`、`dev_i2c2`（PF1/PF0）、`dev_i2c3`（PE0/PE1）

满足 DL-02.1 ~ DL-02.5。真板扫描结果：
I2C2 = `0x10`(ES8388) `0x1e`(AP3216C) `0x68`(ICM-20608)，I2C3 = `0x38`(AHT21)。

### 步骤 3：sensor 子系统 v1（DL-03）

- `device/sensor/sensor.h/.c`：`struct sensor_value`、`sensor_sample_fetch`、
  `sensor_channel_get`、`sensor_driver_api`、通道枚举、整数单位换算
- 只做 v1，理由与省略项见 ADR `docs/decisions/sensor-api-v1.md`

满足 DL-03.1 ~ DL-03.4。

### 步骤 4：ICM-20608 驱动（DL-04）

- `device/sensor/icm20608.{h,c}`：sensor v1 适配（`sample_fetch` 一次突发读 14 字节，
  `channel_get` 换算成 m/s²、rad/s、°C），量程/低通从实例配置传入
- `board/devices.c` 注册 `dev_icm20608`（I²C2 @0x68，**PRE_KERNEL_2**，见下）
- 新增 `tests/sensor_read` 与 `tools/verify-sensor.sh`

满足 DL-04.1 ~ DL-04.7。真板实测：`|a|` 982 mg、陀螺零偏和 5.6 dps、模温 33.6 °C，
连续读无失败。

踩坑：
1. **`Board_Init()` 只跑到 `PRE_KERNEL_2`。** 一开始把传感器注册在 `POST_KERNEL`
   （照 Zephyr 的习惯），结果裸机自检固件里它根本初始化不到——`POST_KERNEL` 是
   `app/main.c` 在 `OSInit()` 之后才触发的。这颗驱动只用 `HAL_Delay`、不需要内核，
   改到 `PRE_KERNEL_2` 后就正常了。
2. **整数开方用 `int32_t` 会算成 0。** 逐位逼近算法里有 `v <<= 2`，1e6 量级的输入
   左移几次就溢出成负数，随后的 `v >> 30` 做符号扩展，结果恒为 0。必须用 `uint32_t`。
3. `Log_Printf` 的补零宽度实现有错（`%03ld` 打出 `7` 而不是 `007`），已重写 `fmt_unsigned`。

### 步骤 4b：AP3216C 与 AHT21 驱动（DL-05、DL-06）

- `device/sensor/ap3216c.{h,c}`：逐寄存器读 0x0A..0x0F，输出 LIGHT/PROX/IR（原始计数）
- `device/sensor/aht21.{h,c}`：0x71 状态 → 必要时 0xBE/0xE1 初始化 → 0xAC 触发 → 等 90 ms → 读 7 字节
- `board/delay.{h,c}`：统一的 `Delay_Ms()`，驱动不直接调 `HAL_Delay`
- `board/devices.c` 注册 `dev_ap3216c`（PRE_KERNEL_2, 20）与 `dev_aht21`（PRE_KERNEL_2, 30）
- `tests/sensor_read` 扩展成读三颗，`tools/verify-sensor.sh` 增加 DL-05/DL-06 检查

满足 DL-05.1~05.5、DL-06.1~06.4。真板实测：未遮挡 `als=1100..1216 prox=0..12`，
用手盖住后 `als=0..84`、`prox` 峰值 `911`（113 帧样本）；`25.25 °C / 40.7 %RH`、
标定位已置。物体的高位检测标志始终为 0，判断遮挡只能看 `prox` 数值。

踩坑（来自 Zephyr 侧，这里复现确认）：
- **AP3216C 不能用突发读**：6 字节突发读会返回全 0，或把同一个 16 位字重复三次，
  于是 ALS/IR/PS 看起来一样。逐寄存器读同一个时刻却是 `00 00 08 00 07 00`。
  同一条总线上的 ICM-20608 用 14 字节突发读完全正常——是这颗片的特性。
- **AHT21 转换要等 90 ms**，且读回的第一个字节 bit7 是忙标志，忙就再等 40 ms。
- AP3216C 的 16 位字是**低字节在前**，ICM-20608 是**高字节在前**，同一份 `le16`/`be16` 别搞混。

### 步骤 5：采样任务与时序（DL-07）

- `app/sampler.{h,c}`：三个采样任务 + 样本输出任务，`OSQ` 深度 32，I²C2 事务用互斥量保护
- `board/dwt.{h,c}`：DWT 周期计数器；`device/i2c/i2c_gpio.c` 改为共用它（时间基准只有一份）
- `board/delay.c`：`Delay_Ms()` 走弱符号 `Delay_Ms_Os()`，`app/os_glue.c` 提供强符号
  （`OSRunning` 为假时忙等，为真时 `OSTimeDly`）
- `app/os_cfg.h`：打开 `OS_Q_EN`
- `app/app_cfg.h`：采样任务用 2/3/4，LED 6、按键 7、输出 8；互斥量 PIP 用 1（I²C2）与 5（控制块）
- `tools/verify-sampler.sh`、`tools/verify.sh` 的 `OSTaskCtr` 期望值改为 8

满足 DL-07.1~07.7。真板实测：200/10/1 Hz、周期 4999..5000 µs、唤醒迟到 ≤261 ns、
投递失败 0、序号断号 0、错过截止 0。

踩坑（三个都会"编译通过、读数是垃圾"）：
1. **`OSQPost()` 只存指针**，把任务栈上的局部变量地址投进去，消费者取到时栈槽已被覆盖。
   表现是消费侧序号几乎每帧断号。必须用和队列同深度的落地环形池，取槽/填写/投递放同一个临界区。
2. **AHT21 转换要 90 ms，不能持锁等**。把三颗传感器都塞进同一把 I²C 锁时，AHT21 在
   `OSMutexPend` 期间持锁睡眠，200 Hz 任务被拖 90 ms（实测周期拉到 90 ms、丢 18 个周期）。
   AHT21 独占 I²C3，不该拿 I²C2 的锁。
3. **DWT 的微秒计数 25.6 秒回绕一次**，直接 `now_us - prev_us` 会在回绕时得到 42 亿的"周期"。
   用周期数相减，无符号 32 位天然处理回绕。

另外两个测量陷阱：
- 输出任务一开始"500 ms 醒一次"：200 Hz × 0.5 s = 100 条 > 队列深度 32，
  投递失败每秒上百条。改成 50 ms 抽干、500 ms 打印。
- 脚本用 `posted == consumed` 判丢样本是错的（两者不在同一时刻读）。
  改成看固件里消费侧的序号连续性。

### 步骤 6：显示屏与画布（DL-08）

- `vendor` 补 `stm32f4xx_hal_sram.c` 与 `stm32f4xx_ll_fsmc.c`（用星火一号 SDK 的同代版本，
  Zephyr 模块里的新版本与 vendor 的头文件签名不兼容）
- `board/lcd.{h,c}`：FSMC 引脚（AF12）、NE3 8 位 8080、读写两套时序、硬复位、背光、TE 脚
- `device/display/{display.h,st7789v.c,gfx.c,font5x7.h}`：驱动 + 条带画布 + 5×7 字体
- `board/devices.c` 注册 `dev_lcd`（PRE_KERNEL_2/40）
- 新增 `tests/lcd_test` 与 `tools/verify-lcd.sh`

满足 DL-08.1~08.6。真板实测：TE 60 Hz、满屏 13376 µs、画布页 21251 µs。

判断硬件用了三处交叉验证：
1. Zephyr 板级 DTS（引脚、RS=A18、时序、面板参数）；
2. 星火一号 SDK 的 `drv_lcd.c`（真正在这块板上跑过的 FSMC 配置）；
3. 探针：TE 引脚的脉冲数。

踩坑：
1. **Zephyr 的 DTS 只列了 D0-D7**，但 SDK 的 `HAL_SRAM_MspInit` 把 **D0-D15 全配了**。
   按 DTS 理解"只有 8 根线"会走偏；实际是 8 位 FSMC 模式但从 D0-D7 走数据。
2. **FSMC 的读时序必须与写分开**（扩展模式 BTR/BWTR）。只设一套时，读回值每次都不一样。
3. 模式 A 只用到 `ADDSET`/`DATAST`；我第一版把 `ADDHLD`/`CLKDIV`/`DATALAT`/`BUSTURN`
   也设了非 0，读回更乱。SDK 的做法是只设这两个。
4. **Zephyr 的 `mipi_dbi_stm32_fmc` 只支持 16 位总线**，与板级 DTS 里写的 8 位冲突——
   所以不能把 Zephyr 侧当成"已验证"的参考，只能当参数来源。
5. `snprintf` 会把 newlib 的 printf 拉进来（链接报 "dangerous relocation"），
   自检固件里改手写十进制格式化。

### 步骤 7a：datalogger 应用与三页界面（DL-09）

- `app/datalogger_main.c`：datalogger 固件入口，与主固件共用板级/设备/内核
- `app/ui.{h,c}`：三页界面（环境/振动/采样状态）+ 按键任务
  - 页面用条带画布逐条绘制；`Gfx_Visible()` 先挡住与当前条带无交集的图元
  - 任务间只用一个 32 位状态字（页号/刷新率/背光/脏位），不用互斥量
  - 手写定点格式化（不用 printf，避免拉进 newlib）
- `app_cfg.h` 加 `UI_TASK_PRIO 5`；`sampler` 增加角速度全局
- 新增 `tools/verify-ui.sh`

满足 DL-09.1~09.5。真板实测：单页 31711 µs（绘制 4137 + 推屏 27572）、状态机 5 步通过、
采样零丢样零超时。

### 步骤 7c：按键交互修正（DL-09.6）

真实按键测出来的问题：**UP 短按切背光**，屏一黑用户什么都看不到，被当成死机/重启。

- 改成**长按 1 秒**才切背光，短按不动作（`Task_Key` 里轮询 `KEY_ReadRaw()` 判按住时长）
- 屏幕底部加常驻操作提示（`L/R:page  UP/DOWN:rate`）
- 加按键日志 `g_ui_key_log[]`（每条记 `(事件 << 8) | 原始引脚字节`）与开机
  `RCC_CSR` 快照 `g_ui_boot_csr`：以后"按了键出怪事"能一次分清是
  硬件位序、消抖、映射还是真复位

后来又把 UP 从"长按切背光"改成"加快刷新率"：DOWN 降、UP 升才对称，
背光硬塞在 UP 上既不对称、又会让人误触后以为死机。背光改成常亮，不占按键。

排障经验：先别猜硬件，**先让固件把"它看到了什么"记下来**。这次靠日志确认了
UP 的原始字节是 `0x08`、一次按压一个事件、`RCC_CSR` 只有 ST-Link 烧写留下的
NRST 标志——问题在交互设计，不在驱动。

踩坑与发现：
1. **"脏位决定是否重绘"是错的**：页面显示实时数据，脏位只标记状态变化。
   第一版按脏位重绘，页面画一次就再也不动了（`g_ui_pages` 恒为 1）。
2. **每页图元对 16 条条带各画一遍**：整页 58 ms。加 `Gfx_Visible()` 先挡掉无交集的
   图元后降到 21 ms（`lcd_test` 口径）。
3. **`Gfx_Begin()` 已经清条带**，页面里再画一遍背景色等于每页多刷一次整屏。
4. 单页 31.7 ms 里 27.6 ms 是推屏，但同一块屏在 `lcd_test`（无其他任务）里只要 13.4 ms——
   **多出来的是被软 I²C 采样抢占**。100 kHz 软 I²C + 200 Hz 采样约 40% CPU。
   提到 400 kHz 是现成的优化（ICM-20608 支持）。

### 步骤 7b：配置持久化（DL-10）

- `board/cfg_store.{h,c}`：内部 Flash 最后一个扇区（0x080E0000，128 KB）的追加日志
  - 记录：magic + seq + len + CRC32(seq,len,data) + 数据（4 字节对齐）
  - 加载扫到第一个不合法位置，取最后一条 CRC 正确的
  - 保存接在最后一条之后；空间不够才擦除；保存游标缓存在 RAM
- `app/ui.c`：启动时 `Cfg_Load()` 恢复页号/刷新率/背光，没有配置就写一次默认值；
  按键改变设置后保存
- 新增 `tests/cfg_test` 与 `tools/verify-cfg.sh`；`verify-ui.sh` 增加配置恢复检查

满足 DL-10.1~10.5。真板实测：607 次保存触发擦除，2 次擦除后仍能读回；
坏记录回退通过；datalogger 复位后能读回设置。

踩坑：
1. **`cfg_scan` 遇坏记录后没有推进写入位置**：`end` 只在有效记录上更新，于是坏记录
   之后的每次保存都往同一地址反复写。Flash 不能二次编程，结果是"保存返回成功但
   什么都没写进去"，也永远不会触发擦除。修法：坏记录也推进 `end`；头部都无法解析时
   直接把 `end` 指到扇区末尾，逼下一次保存去擦除。
2. **每次保存都扫全扇区**（128 KB）：600 次保存跑了 30 秒。加 RAM 里的保存游标后
   降到 6 秒内。
3. 自检里用 8 字节缓冲去读 200 字节记录会返回 `CFG_ERR_PARAM`，被误判成"擦除后读不回"。

### 步骤 8：加速度频谱（DL-11）

- `app/fft.{h,c}`：1024 点 radix-2 FFT + Hann 窗，缓冲放 CCM（22 KB）
- `app/fastmath.{h,c}`：自带 `Fm_Sinf`/`Fm_Cosf`（7 阶泰勒 + 象限归约，误差 6e-6）
  与 `Fm_Sqrtf`（`vsqrt.f32`）——`nano.specs` 下没有 `sinf`/`cosf`
- 采样任务每个样本把合加速度的模推进 FFT 环形缓冲（200 Hz）
- 界面新增第 4 页频谱：每 1 秒算一次，232 根竖线（sqrt 压缩），峰值读数
- 启动时跑一次合成正弦自检（5 Hz、幅度 1000）验证 bin 与幅度
- 新增 `tools/verify-fft.sh`；页数从 3 改成 4（状态机自检同步）

满足 DL-11.1~11.6。真板实测：自检 bin 26（5.078 Hz）、幅度 900.3、单次 5461 µs。

踩坑：
1. `--specs=nano.specs` 里没有 `sinf`/`cosf`（链接直接 undefined reference）；
   `__builtin_sqrtf` 在默认 `-fmath-errno` 下也仍会调 libm。要么链完整 libm，
   要么自带实现——本项目选自带（固件小、行为确定）。
2. `vsqrt.f32` 的内联汇编输出约束要写 `=&t`，否则 GCC 报 "impossible constraints"。
3. 频谱一开始只在第 4 页计算，导致"切到该页要等 5 秒"，且没按键时永远是 0。
   改成界面任务每 1 秒算一次、与页无关。

### 步骤 9：采集卡帧协议（DL-12）

- `core/crc32.{h,c}`：CRC32 提到 core（配置存储与帧协议共用一份实现）
- `app/proto.{h,c}`：帧编码与发送。帧 = `A5 5A | type | len | payload | crc32`；
  样本载荷 24 字节（t_us、src、seq、q0、v[4]），整帧 33 字节
- 输出任务把每条样本转成帧写进串口环形缓冲（不阻塞，满了丢帧计数）
- `datalogger_main` 启动后 `Proto_SetEnabled(1)`：主固件不打开，避免淹掉日志
- `tools/dl_acquire.py`（接收 + 校验 + 统计）与 `tools/verify-acquire.py`（端到端）

满足 DL-12.1~12.6。真板实测：ICM 间隔中位数 4999 µs（200.0 Hz）、AP 99977 µs、
AHT 999783 µs、间隔 100% 落在 ±1 ms 内；固件侧投递失败 0、断号 0、串口溢出 0。

踩坑：
- 先烧写再开串口会丢一大段：USB CDC 没有流控，板子起来后 6.6 KB/s 直接把
  ST-Link 的缓冲灌满。验证脚本必须**先开端口、再复位板子**。
- 主固件也链接 `app/sampler.c`（它同样在采样），所以采集卡要在 datalogger 里
  显式打开，否则调试日志会被样本帧淹掉。
- **溢出时会写出半截帧**：第一版按"头 → 载荷 → 尾"分三次写环形缓冲，中途写满
  就留下残帧，接收端记成 CRC 错与断号。改成整帧先拼好、先用 `UART_TxFree()`
  判空间、不够就整帧丢弃。
- **时间戳不能用 DWT 的微秒值**：DWT 是 32 位周期计数，168 MHz 下 25.6 秒回绕一次，
  除以 168 得到的微秒数每 25.6 秒归零，接收端分不清"回绕"与"落后"。
  改成固件里用临界区累加周期差，维护单调 48 位微秒。
- **PC 侧偶发 CRC 错/断号不是样本丢失**：那是 USB CDC 无流控的传输层问题；
  判据要看固件侧的投递失败/断号/串口溢出三个计数器。
- 速率要用"相邻帧间隔中位数"，不能用"帧数 / 墙钟时长"（USB 会把积压帧一起送来）。

## 暂停点（2026-11-30）

本轮到此为止，代码都在 `main` 上、全部已提交，`check`/`build`/`static` 三条全过。

**目录已经归位**：`app/main.c` 就是 datalogger 的入口（主固件），LED/按键演示移到
`tests/led_demo/`（`led_demo` 目标）；其余自检固件都在 `tests/` 下，
原来那个 `samples/` 名字容易让人以为是"示例代码"。

**板上当前跑的是 `spark1_datalogger`**（三传感器 200/10/1 Hz 采样 + 四页界面 +
配置持久化 + FFT 频谱 + 串口采集卡 + 板载 Flash 日志）。

**还没人看过的东西**（功能已完成，只缺人眼/人手确认）：

- 界面观感：四页布局、字号、配色是否好看、数字排布是否易读
- 真实按键手感：UP/DOWN 换档、LEFT/RIGHT 换页、长按是否顺手
- 最近一次修的是"换档后标题栏 Hz 不更新"，修完还没人按过验证
  （读 `g_ui_rate_changes` / `g_ui_full_redraws` 可以远程确认）

**下面这些是已经实测过的数字**，下次接着做时可以用作对比基线：

| 指标 | 实测值 |
|---|---|
| 采样周期 | 4999 µs（200 Hz），唤醒迟到 ≤261 ns |
| 丢样 | post_fail 0、消费侧断号 0、日志环丢弃 0 |
| 一页绘制 | 20.4 ms（推屏 16.7 + 图元 3.6）；25 Hz 档实测 13 帧/秒 |
| FFT | 1024 点 2728 µs（无干扰）/ 5461 µs（并发采样） |
| 日志 | 4 KB 块，擦 54 ms + 页写 1981 µs；8 MB ≈ 全速 19 分钟 |
| 采集卡 | 200.0 / 10.0 / 0.9 Hz，帧 CRC 0 错 |

## 剩余工作

步骤 1～9 已全部完成（DL-01～DL-12），下面只剩推迟项与优化项。

### 步骤 10：板载 Flash 掉电安全日志（DL-13）

**TF 卡取消**：板载 W25Q64 的 8 MB 够用，不做 SDIO + FATFS。

- `device/spi/`：spi 子系统 + STM32F4 驱动（SPI2，10 MHz）
- `device/flash/w25q.{h,c}`：W25Q64 驱动（JEDEC 0xEF4017、页写、4 KB 擦除、忙等待）
- `board/devices.c`：SPI2 引脚（PB13/PC2/PC3，AF5）、CS=PB12、`dev_gpiob`
- `app/log_store.{h,c}`：4 KB 块 + **块头最后写**（掉电安全）、环形覆盖、启动扫描
- `app/proto.c`：帧同时发串口与写日志（线上格式 = 落盘格式，一份解析器两用）；
  `Proto_SetSampleStream()` 让导出期间暂停采样流
- 串口命令 `'D'` 触发导出（`Log_Dump()` 按 512 B 切片发 BLOCK 帧）
- 新增 `tests/flash_test`、`tools/verify-flash.sh`、`tools/log_dump.py`、
  `tools/verify-log.sh`

满足 DL-13.1~13.8。真板实测：124 块 / 503888 字节 / 14290 帧、坏 CRC 帧 0；
撕裂块被跳过并正确续写。

踩坑（五个，都是"看起来通了但数据不对"）：
1. **SPI2 外设时钟没开**：`clk_bit` 定义了却没用，JEDEC ID 读回全 0。
2. **页写循环按 256 推进**：数据区从块头之后 +16 开始，首页只能写 240 字节，
   每页漏 16 字节（一块漏 240 字节），CRC 直接对不上。
3. **块切片被当成超长帧丢弃**：`proto_send` 的缓冲按样本帧留了 256 字节，
   而块切片载荷 518 字节 → 导出时一个块都发不出去。
4. **导出时把整个协议关了**：`Proto_SetEnabled(0)` 连导出自己的块帧也挡掉了。
   要区分"暂停采样流"（`Proto_SetSampleStream`）与"关闭协议"。
5. **518 字节局部数组放在 1 KB 栈的输出任务上**：栈被压穿，串口状态机彻底错乱。
   改成静态缓冲，并把输出任务栈加到 384 字。

另外把串口发送从"HAL 逐字节中断接力"换成**自己的 TXE 中断排空环形缓冲**：
前者出过"卡在等 TC"的偶发死锁（`s_tx_busy` 保持 1、TXEIE 已清、TCIE 开着却不进中断），
表现为串口偶发完全不发数据。

### 步骤 7d：界面绘制提速（实测驱动）

用户反馈"最高档 15 Hz 太低"。查下来瓶颈不是设定值，而是**一页要 61 ms**：

| 改动 | 一页耗时 | 说明 |
|---|---|---|
| 原始 | 61.4 ms | 整屏 16 条条带全推 |
| 只刷动态区间 | 30.7 ms | 标题栏/页脚是静态的，不必每帧重刷 |
| 画布改线上字节序 | **20.4 ms** | 推屏从"每像素移位"变成纯字节拷贝（54 → 16.7 ms） |

于是最高档从 15 Hz 提到 **25 Hz**（实测约 13 帧/秒）。
25 Hz 档下每帧 30.9 ms（多出来的部分是被采样任务抢占）。

关键发现：`display_fill` 填满整屏只要 13.4 ms，而 `display_write` 同样面积要 54 ms——
差 4 倍。原因是后者每个像素要做一次取数 + 两次移位，而 FSMC 8 位总线只认"按字节丢"。
把画布换成字节序、推屏改成纯拷贝后，两者就一致了。

### 优化项（按实测收益排序）

| 项 | 收益 | 代价 |
|---|---|---|
| I²C 提到 400 kHz | 软 I²C 采样占用从约 40% 降到约 10%，界面与 FFT 都宽松 | 改半周期参数，需逻辑分析仪确认时序 |
| 界面继续提速 | 现在一页 20 ms，推屏 16.7 ms 已接近 FSMC 上限；再快只能减少刷新面积 | 需要更细的脏矩形 |
| 日志容量（8 MB ≈ 19 分钟） | 降采样 ICM（例如 50 Hz）可到约 1 小时 | 改采样率或只记部分通道 |
| 按键写入节流（停 1 秒再存） | 每次按键不再立刻写 Flash | 小改动，需处理掉电丢失最后设置的窗口 |
| 加速度零偏标定 | 移植 `dl_cal.c`，静止时扣除零偏 | 需要静止样本 |
| 按键与观感的物理确认 | 状态机已软件自检，真实按键与观感仍需人看一次 | 人工 |

## 可复用的 Zephyr 侧文件

| 文件 | 用途 | 依赖 |
|---|---|---|
| `dl_fft.c` | 1024 点 radix-2 FFT | 无 |
| `dl_gfx.c` + `dl_font5x7.h` | 条带画布 + 5×7 字体 | 无 |
| `dl_format.c` | 4 KB 块编解码（阶段 10 用） | 无 |
| `dl_cal.c` | 加速度零偏估计 | 无 |
| `spklog_read.py` / `dl_acquire.py` | PC 端工具 | pyserial |

## 已知风险

- **软 I²C 时序被打断**：位翻转在任务态进行，被更高优先级任务或中断抢占会拉长时钟。
  200 Hz 采样时需实测；必要时把 I²C 事务期间的代码放进临界区。
- **亚毫秒时序**：uC/OS-II 节拍 1 ms，5 ms 采样周期需要 DWT 补足最后一毫秒的抖动。
- **FSMC 的 HAL 源文件缺失**：`vendor` 里只有 `hal_sram.h`/`ll_fsmc.h`，需从板子 SDK 补 `.c`。

## 验证记录

见各步骤与 `tools/verify-bus.sh`、`tools/verify-fpu.sh`、`tools/verify.sh` 的实际输出。
