# 变更记录

按版本记录用户能感知的行为变化与升级注意事项。不记开发过程。

## 未发布

### 加速度频谱页

- 新增 `app/fft.{h,c}`：1024 点 radix-2 FFT + Hann 窗，缓冲放 CCM（22 KB），
  移植自 Zephyr 侧 `dl_fft.c`。0..100 Hz、分辨率 0.195 Hz。
- 新增 `app/fastmath.{h,c}`：自带 `sinf`/`cosf`（误差 6e-6）与 `sqrtf`（`vsqrt.f32`）。
  `--specs=nano.specs` 下没有 `sinf`/`cosf`，链完整 libm 又要多带几十 KB。
- 采样任务把合加速度的模推进 FFT 环形缓冲；界面新增第 4 页频谱（每 1 秒算一次，
  与当前页无关），232 根竖线 + 峰值读数。
- 启动时跑一次合成正弦自检（5 Hz、幅度 1000）验证 bin 与幅度归一化。
- 新增 `tools/verify-fft.sh`；页数 3 → 4，状态机自检同步。

真板实测（2026-11-30）：自检峰值 bin 26（5.078 Hz）、幅度 900.3；
单次 FFT 2728 µs（无干扰）/ 5461 µs（与采样并发）；静态时实时峰值约 0.85 mg。

升级注意：`STM32F407ZGTx_FLASH.ld` 新增 `.ccmram` 段（NOLOAD），
CCM 只能由 CPU 访问，不要往里放需要 DMA 的缓冲。

### 配置持久化

- 新增 `board/cfg_store.{h,c}`：内部 Flash 最后一个扇区（0x080E0000，128 KB）的
  追加日志，每条记录带 magic / seq / len / CRC32。加载取最后一条 CRC 正确的；
  写满才擦除。一个扇区约能写 600 条记录。
- datalogger 的界面设置（页号、刷新率档、背光）现在会持久化：启动时读回，
  按键改动后保存。
- 新增 `samples/cfg_test` 与 `tools/verify-cfg.sh`。

真板实测（2026-11-30）：607 次保存触发擦除、2 次擦除后仍能读回；
人为写坏的记录被 CRC 拒绝并回退到上一条；datalogger 复位后设置恢复。

升级注意：
- 保存一条记录约 3 ms、擦除 128 KB 约 1~2 秒，**期间 CPU 停住取指**，采样会丢样。
  只在用户改设置后保存，不要周期保存。
- `cfg_test` 会清掉最后 128 KB（含已保存的配置）。

### datalogger 应用与三页界面

- 新增 `spark1_datalogger` 固件：与主固件（LED 演示）共用板级/设备/内核，应用层是
  三个采样任务 + 三页界面（环境 / 振动 / 采样状态）。四键：上一页、下一页、
  刷新率三档（30/10/2 Hz）、背光开关。
- 界面用条带画布逐条绘制，任务间只用一个 32 位状态字，不引入新互斥量；
  数值格式化手写，不用 printf。
- `device/display/gfx` 新增 `Gfx_Visible()`，先挡掉与当前条带无交集的图元：
  整页绘制从 58 ms 降到 21 ms。
- 新增 `tools/verify-ui.sh`。真板实测：单页 31711 µs、状态机 5 步通过、采样零丢样。

升级注意：整屏 FSMC 写只要 13.4 ms，界面一页却要 27.6 ms——差额是被 100 kHz 软 I²C
的 200 Hz 采样抢占（约占 40% CPU）。把 I²C 提到 400 kHz 可降到约 10%。

### 显示屏与条带画布

- 新增 `board/lcd.{h,c}`（FSMC NE3、8 位 8080、读写分开的两套时序、复位/背光/TE 脚）
  与 `device/display/`（`display_write`/`display_fill`、ST7789V3 驱动、条带画布 + 5×7 字体）。
- 不做整屏帧缓冲：240×240 RGB565 要 115 KB，改成一次 16 行（7.7 KB）。
- 新增 `samples/lcd_test` 与 `tools/verify-lcd.sh`。真板实测：TE 60 脉冲/秒、
  全屏填色 13376 µs（74 fps）、画布整页 21251 µs（47 fps）。

升级注意：
- 这块板子的 LCD **读通路不成立**（读回恒定在 0x80 附近），不要依赖读回值；
  用 TE 引脚脉冲数判断面板是否在跑。
- Zephyr 板级 DTS 只列了 D0-D7，但 SDK 把 D0-D15 都配了；FSMC 用 8 位模式。
- FSMC 读时序必须与写分开（扩展模式），模式 A 只有 ADDSET/DATAST 有意义。
- `snprintf` 会拉进 newlib printf，自检固件里手写格式化。

### 采样任务与时序（200 / 10 / 1 Hz）

- 新增 `app/sampler.{h,c}`：三个采样任务 + 最低优先级的输出任务，样本经 `OSQ`
  （深度 32）交接；采样任务里不打印。周期用 DWT 绝对截止时间，粗睡后忙等最后 1 ms。
- 新增 `board/dwt.{h,c}`（时间基准只有一份）；`Delay_Ms()` 走弱符号后端，
  `OSRunning` 为真时用 `OSTimeDly`。
- `app/os_cfg.h` 打开 `OS_Q_EN`；`app/app_cfg.h` 重排优先级并加编译期检查。

真板实测：200/10/1 Hz 速率正确，周期 4999..5000 µs，唤醒迟到 ≤261 ns，零丢样、零超时。

升级注意：
- `OSQPost()` 只保存指针，投递栈上局部变量的地址会让消费者读到被覆盖的数据。
- 不要把慢外设的等待（AHT21 转换 90 ms）放进共享的 I²C 锁里。
- DWT 的微秒计数 25.6 秒回绕一次，测周期要用周期数相减。

### 传感器驱动与总线

- 新增 `device/sensor/`（sensor v1：`sample_fetch` + `channel_get`）与三颗传感器驱动：
  ICM-20608（I²C2 @0x68）、AP3216C（I²C2 @0x1E）、AHT21（I²C3 @0x38）。
- 新增 `device/i2c/`（通用事务 + 软 I²C 位翻转驱动）与 `board/uart.{h,c}`
  （USART1 115200、中断 + 2 KB 环形缓冲、自带 `Log_Printf`）。
- 新增 `samples/sensor_read`、`samples/bus_scan` 与 `tools/verify-sensor.sh`、
  `tools/verify-bus.sh`。

真板实测：`|a|` 982 mg、陀螺零偏 5.6 dps、模温 33.6 °C；光照 1100..1216、手遮挡时
接近量 911；25.33 °C / 40.8 %RH；I2C2 扫描到 0x10(ES8388) 0x1e 0x68，I2C3 扫描到 0x38。

升级注意：AP3216C 不能用突发读（会返回全 0 或把同一个字重复三次），要逐寄存器读；
它的 16 位字是低字节在前，ICM-20608 是高字节在前。

## 0.1 系列（已合入 main）

按时间顺序，细节见 git 历史与 `docs/`：

- **改用硬件浮点**：全工程 `-mfloat-abi=hard -mfpu=fpv4-sp-d16`，移植层无条件保存
  `S16-S31`，`OSTaskStkInit` 为每个任务预留 16 字并写好初始 `EXC_RETURN`。
  软浮点与硬浮点固件不能混链，切换模式要换构建目录。
- **初始化机制与板级层重构**：`SYS_INIT()` / `DEVICE_DEFINE()` 按 (级别, 优先级) 排序，
  段名末尾带条目名保证同优先级顺序确定；`BSP/` 拆成 `board/`、`core/`、`device/`。
- **设备框架**：设备对象 + 链接器段注册 + `gpio`/`led` 子系统，初始化靠注册不靠调用次序。
- **按键控制**：四键消抖 + 显示模式切换，共享控制块用互斥量保护（PIP 有编译期检查）。
- **移植到星火一号**：野火 F103 LED 例程移植到 STM32F407ZG + uC/OS-II，168 MHz 主频、
  SysTick 1 kHz、向量表与 PendSV/SVC 按 CM4F 重写。
