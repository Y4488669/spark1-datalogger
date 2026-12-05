# 变更记录

按版本记录用户能感知的行为变化与升级注意事项。不记开发过程。

## 未发布

### 项目说明书

- 新增 [docs/manual.md](docs/manual.md)：整机分层、启动顺序（含实际注册表）、
  九个任务的优先级/栈/周期、数据通路、内存地图、六个关键机制、串口协议、
  验证矩阵、能力边界、"要改功能动哪几处"。README 首屏与知识入口都指向它。
- README 与 `docs/overview.md` 里描述 LED 演示的段落改成当前主固件；
  overview 的任务表改为指向说明书（避免两处维护）。
- 清掉随 LED 演示一起失效的配置：`app_cfg.h` 的 `LED_TASK_PRIO`、`LED_TASK_STK_SIZE`、
  `CTRL_MUTEX_PRIO` 都没有使用方了，`app/sampler.c` 开头的编译期检查同步收窄到
  I²C 互斥量（1 号）对三个采样任务（2/3/4）。

### 采集卡帧协议

- 新增 `app/proto.{h,c}`：帧格式 `A5 5A | type | len | payload | crc32`，
  样本载荷 24 字节（时间戳、来源、序号、四路数值），整帧 33 字节。
  发送写进串口中断环形缓冲，满了丢帧计数，不阻塞采样。
- 新增 `core/crc32.{h,c}`（配置存储与帧协议共用一份 CRC32 实现）。
- `spark1_datalogger` 启动后打开采集卡；主固件保持关闭，避免样本帧淹掉调试日志。
- 新增 `tools/dl_acquire.py`（PC 端接收/校验/统计）与
  `tools/verify-acquire.py`（先开串口再复位板子的端到端验证）。

真板实测（2026-11-30）：ICM 间隔中位数 4999 µs（200.0 Hz）、AP3216C 99977 µs、
AHT21 999783 µs；ICM 间隔 100% 落在 5 ms ± 1 ms 内；固件侧投递失败 0、
消费侧断号 0、串口溢出 0。

升级注意：
- 时间戳改成**单调 48 位微秒**（载荷 24 → 26 字节）。DWT 的 32 位周期计数
  25.6 秒就回绕，直接用微秒低位会让接收端分不清回绕与落后。
- 接收端先打开串口再复位板子：USB CDC 没有流控，板子先跑起来的话
  ST-Link 缓冲会被 7 KB/s 的样本流灌满。
- PC 侧偶发 CRC 错/断号属于 USB 传输层丢失，不是样本丢失；判据是固件侧的
  三个计数器（投递失败、消费侧断号、串口溢出）都为 0。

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

### 板载 Flash 掉电安全日志

- 新增 `device/spi/`（spi 子系统 + STM32F4 驱动，SPI2 10 MHz）与
  `device/flash/w25q.{h,c}`（W25Q64：页写、4 KB 擦除、JEDEC ID）。
- 新增 `app/log_store.{h,c}`：4 KB 块的追加日志，**块头最后写**——
  断电时该块被判无效，重启从上一块末尾继续；写满后环形覆盖最旧的块。
- 采集卡的帧同时写进日志：**线上格式 = 落盘格式**，PC 端一份解析器两用。
- 串口命令 `'D'` 触发导出（`tools/log_dump.py` 接收并校验）。
- 新增 `tests/flash_test`、`tools/verify-flash.sh`、`tools/verify-log.sh`。

真板实测（2026-11-30）：JEDEC `0xEF4017`、扇区擦除 54 ms、页写 1981 µs；
撕裂块被跳过且续写正确；导出 124 块 / 503888 字节 / 14290 帧、坏 CRC 帧 0。
容量：8 MB ≈ 全速（211 帧/秒）**约 19 分钟**；降采样可延长。

升级注意：
- **串口发送改成自己的 TXE 中断排空环形缓冲**。原先用 HAL 逐字节中断接力，
  出过"卡在等 TC"的偶发死锁（表现为串口偶发完全不发数据）。
- 串口现在也能收（单字节命令进 8 字节 FIFO），`UART_ReadByte()` 读它。
- TF 卡方案取消：板载 8 MB 够用，不做 SDIO + FATFS。

### 配置持久化

- 新增 `board/cfg_store.{h,c}`：内部 Flash 最后一个扇区（0x080E0000，128 KB）的
  追加日志，每条记录带 magic / seq / len / CRC32。加载取最后一条 CRC 正确的；
  写满才擦除。一个扇区约能写 600 条记录。
- datalogger 的界面设置（页号、刷新率档、背光）现在会持久化：启动时读回，
  按键改动后保存。
- 新增 `tests/cfg_test` 与 `tools/verify-cfg.sh`。

真板实测（2026-11-30）：607 次保存触发擦除、2 次擦除后仍能读回；
人为写坏的记录被 CRC 拒绝并回退到上一条；datalogger 复位后设置恢复。

升级注意：
- 保存一条记录约 3 ms、擦除 128 KB 约 1~2 秒，**期间 CPU 停住取指**，采样会丢样。
  只在用户改设置后保存，不要周期保存。
- `cfg_test` 会清掉最后 128 KB（含已保存的配置）。

### 初始化顺序改成"全部靠注册"，并修掉两个真问题

- **`OSInit()` 变成 init 条目**：注册在 `PRE_KERNEL_1` 优先级 5（时钟之后、节拍之前）。
  原先它在 `main()` 里裸调用，而且晚于 `SysTick_Config()` 打开的节拍中断——
  节拍 ISR 对着没初始化的内核打了半天，靠 `OSRunning == 0` 侥幸返回。
- **`Sampler_Init` / `Ui_Init` 从 `POST_KERNEL` 挪到 `APPLICATION`**：建任务本来就该在这一级。
  `log_boot_init`(30) 与 `proto_boot_init`(40) 也注册进 `APPLICATION`，不再写在 `main()` 里。
- **删掉 `Board_Init()`**：`main()` 现在只有一个循环，逐级跑完 `EARLY`→`APPLICATION` 再 `OSStart()`，
  入口里看不到任何一条具体初始化。
- **注册一律写在文件末尾**：`SYS_INIT()` 集中到文件结尾并按 (级别, 优先级) 排，
  函数定义处不再夹注册语句（`board/board.c` 的 FPU、`board/devices.c` 的 SPI2 引脚
  两条已归位）。`DEVICE_DEFINE()` 例外——它要贴着 `*_config` 与实例结构体。
- **`log_boot_init` / `proto_boot_init` 也各回各家**：前者进 `app/log_store.c`，后者进
  `app/proto.c`（开机开关放 `app_cfg.h` 的 `PROTO_ENABLE_AT_BOOT`）。`app/main.c` 现在
  只剩 `main()`，全部初始化都在声明它的那个文件里。
- **修 hex 不更新**：`hex`/`bin` 生成原本挂在独立 custom_target 上，不在默认构建图里，
  `cmake --build` 只更新 `.elf`——"编译成功、烧写成功，板上跑的是旧固件"。现挂成 POST_BUILD。
- **修导出卡死**：`Log_Dump()` 从输出任务移到最低优先级的日志任务；等串口空间超时改为
  整次导出收手。实测导出中途断开对端后，`投递失败`/`错过截止` 保持 0。
- 两条踩坑记进[排障手册](docs/guides/troubleshooting.md)：hex 不更新、导出把队列卡满。

### 仓库收敛成一个固件

- **8 个自检/演示固件全部删除**：bus_scan、sensor_read、lcd_test、cfg_test、
  flash_test、fpu_context、bringup_led、led_demo。项目已完成并在真板验证过，
  这些固件只服务于当时的调试，留着是噪音。需要回看时用 git 历史。
- 只服务于它们的 6 个脚本一并删除（verify-bus / -sensor / -lcd / -cfg / -flash / -fpu）。
- 保留的验证脚本全部只读主固件：`verify.sh`、`verify-sampler.sh`、`verify-ui.sh`、
  `verify-fft.sh`、`verify-acquire.py`、`verify-log.sh`、`check-static.sh`。
- 当初用那些固件量到的真板数据仍写在需求与 ADR 里；相关验收条目改成
  "（人工验证）+ 验收核对记录"，注明自检固件已随项目收尾删除。

### 主固件换成 datalogger，LED 演示移到 tests/

- **主固件现在是 `spark1_datalogger`**（`app/main.c` 就是它的入口）。
  之前主固件还是 LED 演示，datalogger 只是另一个目标，容易让人以为"主文件没更新"。
- LED/按键演示改名为 `led_demo` 目标，源码移到 `（已删除）`
  （它是 UOS-01~04 的验收入口，不是示例）。
- `samples/` 目录改名为 `tests/`：里面全是自检固件，不是给用户抄的示例。
- `tools/verify.sh` 现在两个固件都能用：按 ELF 里的符号自动切换
  （有采样任务 → 期望 9 个任务、跑界面刷新检查；没有 → 期望 4 个、跑 LED 四态检查）。
- 主固件补上 `OSStatInit()`（界面任务里调用一次），`OSCPUUsage` 现在有意义。

### 界面迭代（已并入上面的结论）

绘制从 61 ms/页 → 20 ms/页（只刷动态区间 + 画布改成线上字节序）；按键语义改成
UP 加快 / DOWN 变慢（25 / 10 / 2 Hz），背光改常亮不占按键；档位变化触发整屏重画，
修掉"换档后标题栏 Hz 不更新"看起来像按键没反应的问题。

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
- 新增 `tests/lcd_test` 与 `tools/verify-lcd.sh`。真板实测：TE 60 脉冲/秒、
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
- 新增 `tests/sensor_read`、`tests/bus_scan` 与 `tools/verify-sensor.sh`、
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
