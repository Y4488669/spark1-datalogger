# 需求：数据记录仪（datalogger）

范围：在 uC/OS-II 上复现 `spark1_datalogger`（Zephyr）的核心功能。状态：当前有效。

## 使用者与场景

使用者是这块板子的作者本人：要一块不依赖电脑就能工作的三传感器记录仪，
同时也是把 Zephyr 的工程做法搬到 uC/OS-II 上的练习。

参考实现是 `/home/y/桌面/zephyr/apps/spark1_datalogger`（2959 行 C），
以及同一 workspace 里已验证过的 `spark1_periph`、`spark1_sensors`、`spark1_storage`、`spark1_lcd`。
Zephyr 侧的实测数据（采样间隔、写盘耗时、丢帧率）直接作为本项目的验收基准。

**当前范围**：串口与日志、软 I²C、sensor 子系统、三传感器驱动、本地界面、频谱、采集卡。
**明确不做（暂时）**：TF 卡日志与掉电续写、W25Q64 + littlefs、USB OTG（先用串口替代）、
音频（ES8388/APU）、Wi-Fi、CAN。

## 功能需求

### DL-01 串口与日志

状态：已验证。

板载 ST-Link 虚拟串口（USART1，PA9/PA10，115200 8N1）作为唯一调试输出，
发送不能阻塞采样任务。

- DL-01.1 上电后串口能打印 ASCII 文本，115200 8N1 可直接读取。
- DL-01.2 发送走中断加环形缓冲：`Log_Printf()` 只做格式化与入队后返回，
  不忙等；缓冲满时丢弃并计数，不阻塞调用者。
- DL-01.3 `Log_Printf()` 支持 `%d %u %x %s %c %lu %lx %%` 与零填充宽度，
  不依赖 newlib 的 `printf`。
- DL-01.4 串口初始化由 `SYS_INIT` 注册在 `PRE_KERNEL_1` 级、优先级 15，
  在 `OSInit()` 之前就可用。

证据：[静态检查](../../tools/check-static.sh)核对中断发送、环形缓冲、丢弃计数、
自带格式化与 `SYS_INIT` 级别；[总线自检固件](../../samples/bus_scan/bus_scan.c)
通过串口输出扫描结果，真板 2026-11-30 连续 14 轮打印稳定。

### DL-02 软 I²C 总线

状态：已验证。

两条位翻转 I²C 总线，供三个传感器使用；两线开漏 + 上拉，能读回电平做应答检测。

- DL-02.1 I²C2（PF1=SCL / PF0=SDA，100 kHz）能扫描到 AP3216C `0x1E` 与 ICM-20608 `0x68`。
- DL-02.2 I²C3（PE0=SCL / PE1=SDA，100 kHz）能扫描到 AHT21 `0x38`。
- DL-02.3 两条总线都作为设备注册进设备框架，`device_is_ready()` 为真。
- DL-02.4 总线事务期间不被调度器切走：半周期延时时用 DWT 周期计数器忙等，
  不用 `OSTimeDly`。
- DL-02.5 提供 `i2c_reg_read_byte` / `i2c_reg_write_byte` / `i2c_burst_read` / `i2c_probe` /
  `i2c_scan` 通用事务，任何 i2c 驱动都能复用。

证据：[verify-bus.sh](../../tools/verify-bus.sh)读固件里的扫描结果，
[静态检查](../../tools/check-static.sh)核对 DWT 忙等与通用事务接口。
真板实测 2026-11-30：I2C2 = `0x10 0x1e 0x68`（0x10 是板载 ES8388 音频 codec）、
I2C3 = `0x38`，连续 14 轮扫描结果一致。

### DL-03 sensor 子系统（v1）

状态：已验证。

照 Zephyr 的 sensor v1 接口建立子系统，供三个传感器驱动共用；**不实现 v2（rtio/异步流式）**。

- DL-03.1 提供 `struct sensor_value`、`sensor_sample_fetch()`、`sensor_channel_get()`
  与 `struct sensor_driver_api{sample_fetch, channel_get}`。
- DL-03.2 通道枚举覆盖加速度三轴/组合、角速度三轴/组合、模温、环境温度、湿度、
  光照、接近、红外。
- DL-03.3 框架内提供 m/s² → 毫重力、rad/s → 0.1 度/秒 的整数换算，
  驱动只输出国际单位，换算只有一份实现。
- DL-03.4 只做 v1 的依据可复核：Zephyr 侧 `spark1_datalogger` 与三个驱动里
  `rtio`/`iodev`/`sensor_read` 出现次数为 0。

证据：[静态检查](../../tools/check-static.sh)核对 v1 接口、通道枚举、整数换算与
"没有 rtio 残留"；真板 `bus_scan` 固件通过 `i2c_scan` 找到三颗传感器，说明总线可用。
取舍见[sensor API 只做 v1](../decisions/sensor-api-v1.md)。

### DL-04 ICM-20608 六轴 IMU 驱动

状态：已验证。

第一颗接入 sensor 子系统的传感器。它的意义是打通"驱动 → sensor v1 → 整数换算 → 串口/记录"
整条链路，另外两颗照同一个形状写。

- DL-04.1 驱动实现 sensor v1 的两个函数入口，经 `sensor_sample_fetch()` +
  `sensor_channel_get()` 能取到加速度三轴、角速度三轴与模温。
- DL-04.2 静止放置时合加速度接近 1 g（与摆放方向无关，取三轴向量长度）。
- DL-04.3 静止放置时三轴角速度都很小（零偏在合理范围内）。
- DL-04.4 模温可读且合理——它同时证明 14 字节突发读的整段数据都有效。
- DL-04.5 连续多帧读取无失败。
- DL-04.6 量程与低通来自实例配置（`board/devices.c`），驱动里不写死：
  加速度 4g、陀螺 500 dps、`DLPF_CFG=3`、`SMPLRT_DIV=0`，与 Zephyr 侧板级 DTS 一致。
- DL-04.7 身份不符（WHO_AM_I ≠ 0xAE）只记录不失败，兼容替代片。

证据：[sensor_read 自检固件](../../samples/sensor_read/sensor_read.c)与
[verify-sensor.sh](../../tools/verify-sensor.sh)。真板实测 2026-11-30（板子平放静止）：
WHO_AM_I = 0xAF、加速度 `(-25, -103, 973) mg`、`|a| = 982 mg`、
三轴角速度绝对值之和 56（0.1 dps）、模温 33.6 °C，连续读无失败。

WHO_AM_I 读到 0xAF 而非 datasheet 的 0xAE：手上这颗不是原厂标识，但读数合理，
所以按 DL-04.7 只记录。合加速度读低约 2%（978~984 mg）也符合这类片的灵敏度误差，
零偏标定留到后面的 `dl_cal` 步骤。

### DL-05 AP3216C 光照 / 红外 / 接近驱动

状态：已验证。

- DL-05.1 经 sensor v1 能读到光照（`SENSOR_CHAN_LIGHT`）、红外（`IR`）、
  接近（`PROX`）三个通道，且至少一个通道有非零读数。
- DL-05.2 接近量在 10 位量程内（`0..1023`）——驱动必须剥掉 bit15 的物体检测标志。
- DL-05.3 用手盖住传感器时接近量明显变大、光照明显变小（人工验证）。
  验收核对：DL-05.3，agent:pi，2026-11-30。
- DL-05.4 数据寄存器**逐寄存器读取**，不用 6 字节突发读：这颗片的自动递增突发读
  会返回全 0 或把同一个 16 位字重复三次（ALS/IR/PS 看起来一样）。
- DL-05.5 输出的是原始计数而不是 lux：还没做光照标定，记录格式里 als/ir/prox
  本来就是 `uint16` 原始值。

证据：[verify-sensor.sh](../../tools/verify-sensor.sh) 与
[sensor_read](../../samples/sensor_read/sensor_read.c)。真板实测 2026-11-30：
未遮挡时 `als=1100..1216`、`prox=0..12`；用手盖住后 `als=0..84`、`prox` 峰值 `911`
（113 帧样本），连续读无失败；
逐寄存器读与突发读的差异见[排障手册](../guides/troubleshooting.md)，
DL-05.4/05.5 由[静态检查](../../tools/check-static.sh)核对。

### DL-06 AHT21 温湿度驱动

状态：已验证。

- DL-06.1 初始化后标定位（状态字节 bit4:3）已置；未置时依次尝试 `0xBE`（AHT21）
  与 `0xE1`（AHT10）初始化命令。
- DL-06.2 温度在 `0..60 °C`、湿度在 `0..100 %`，且与房间环境相符。
- DL-06.3 连续多次转换都能拿到数据（触发后等 90 ms，仍忙时再等一轮）。
- DL-06.4 内部用整数（毫摄氏度、百万分之一湿度），不用 float。

证据：[verify-sensor.sh](../../tools/verify-sensor.sh)。真板实测 2026-11-30：
`25.248 °C`、`40.7 %RH`，标定位已置，连续读无失败。

### DL-07 采样任务与时序

状态：已验证。

三个采样任务跑在 uC/OS-II 上，样本经消息队列交给最低优先级的输出任务。
这是本项目第一次把传感器放进实时任务里，时序与队列的规矩在这里定死。

- DL-07.1 三个采样任务按 200 Hz（ICM-20608）、10 Hz（AP3216C）、1 Hz（AHT21）运行；
  优先级与栈大小只写在 `app/app_cfg.h`。
- DL-07.2 200 Hz 任务的实测周期为 5000 µs（µs 量化误差 ±1），
  唤醒时刻相对截止时间的迟到量在 ±50 µs 内。周期用 DWT 周期计数器的
  **周期数相减**计算：DWT 的微秒计数在 168 MHz 下 25.6 秒回绕一次。
- DL-07.3 样本不丢：队列投递失败为 0，且消费侧看到的每个来源序号连续。
- DL-07.4 错过截止时间的次数为 0。
- DL-07.5 两个共用 I²C2 的采样任务用互斥量保护事务，互斥量的 PIP 比两个使用者都高
  （详见 `app/sampler.c` 的编译期检查）。
- DL-07.6 采样任务里不打印：串口输出由最低优先级的输出任务按 2 Hz 聚合打印，
  每 50 ms 把队列抽干一次。
- DL-07.7 `Delay_Ms()` 在任务态改用 `OSTimeDly` 让出 CPU（`OSRunning` 判断），
  启动阶段仍用 `HAL_Delay`——AHT21 那 90 ms 转换等待不能把 200 Hz 任务堵住。

证据：[verify-sampler.sh](../../tools/verify-sampler.sh) 与
[静态检查](../../tools/check-static.sh)。真板实测 2026-11-30：200 / 10 / 1 Hz
三个任务速率正确；周期 4999..5000 µs；唤醒迟到 125..261 ns；投递失败 0、
序号断号 0、错过截止 0、I²C 读失败 0。

## 当前边界

- 三颗传感器都能读，但还没做零偏标定与光照标定。
- 样本目前只打印统计行，还没有落盘（TF 卡与掉电续写推迟）与上传（阶段 9 的帧协议）。
- **物体检测标志位（PS 的高位）实测一直是 0**，即使 `prox` 到 911 也没置位。
  所以"有没有东西挡住"只能看 `prox` 数值，不能依赖这个标志位。驱动仍然把它解出来
  放在 `data->object_near` 里，只是目前不可靠。
- 采样任务、200 Hz 时序、依赖 DWT 的亚毫秒补足尚未实现。
- 显示、按键界面、频谱、采集卡、TF 卡均未开始。
