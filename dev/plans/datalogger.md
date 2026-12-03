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

## 后续阶段（未开始）

| 阶段 | 内容 | 验收基准（Zephyr 侧实测） |
|---|---|---|
| 4 | 三个传感器驱动：ICM-20608、AP3216C、AHT21 | 读出的加速度在 1 g 附近；量程 accel 4g / gyro 500 dps；AHT21 温湿度合理 |
| 5 | 采样任务：200 Hz / 10 Hz / 1 Hz + `OSQ` 投递 | 丢样 0，实测采样间隔 5000 µs ± 抖动 |
| 6 | 显示：FSMC 8080 + ST7789V（需补 `hal_sram.c` / `ll_fsmc.c`） | 全屏填色、画框写字 |
| 7 | 三页界面 + 四键 + 配置持久化（内部 Flash + CRC + 双备份） | 无电脑改采样率，重启后恢复；刷屏 ≥ 30 Hz |
| 8 | 频谱页：搬 `dl_fft.c`（1024 点，硬浮点） | 0–50 Hz，0.195 Hz/bin |
| 9 | 采集卡：帧协议 + USART1 传输 + `dl_acquire.py` | 10 s 收 2000 条，丢帧 0、坏 CRC 0 |
| 10（推迟） | TF 卡 + 掉电续写（FATFS + 4 KB 块 + CRC） | 真断电与注入撕裂块都能续写 |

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
