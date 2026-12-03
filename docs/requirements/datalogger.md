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

## 当前边界

- 三颗传感器的具体驱动（寄存器配置、量程、换算）尚未实现。
- 采样任务、200 Hz 时序、依赖 DWT 的亚毫秒补足尚未实现。
- 显示、按键界面、频谱、采集卡、TF 卡均未开始。
