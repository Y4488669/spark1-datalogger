# 路线图

状态：当前有效。

本工程是学习用的最小内核例程，方向是“在真实硬件上讲清 uC/OS-II 怎么跑起来”，
不是做成产品。已完成的部分见[需求](../docs/requirements/uos-led-demo.md)。

## 已完成

**内核与框架**（需求见 [UOS 系列](../docs/requirements/uos-led-demo.md)、
[设备框架](../docs/requirements/device-framework.md)）

- 从野火 STM32F103 例程移植到星火一号（STM32F407ZGTx），构建改为 CMake + Ninja + GCC。
- 内核节拍、上下文切换、任务调度在板子上验证通过；改用硬浮点 CM4F 移植层。
- 初始化改为 `SYS_INIT()` / `DEVICE_DEFINE()` 按 (级别, 优先级) 排序。
- 设备框架：`gpio`、`led`、`i2c`（软 I²C）、`sensor`（v1）、`display`（ST7789V3）。

**数据记录仪**（需求见 [datalogger](../docs/requirements/datalogger.md)，
计划见 [dev/plans/datalogger.md](plans/datalogger.md)）

- 串口日志、三颗传感器驱动（ICM-20608 / AP3216C / AHT21）。
- 200 / 10 / 1 Hz 采样任务 + `OSQ`，实测周期 4999..5000 µs、零丢样。
- ST7789V3 240×240 显示、条带画布、四页界面（环境/振动/状态/频谱）、四键。
- 配置持久化（内部 Flash 追加日志 + CRC32，抗掉电）。
- 1024 点 FFT 频谱页，自带 sin/cos/sqrt，缓冲放 CCM。
- 采集卡帧协议（USART1）+ PC 端接收工具，端到端验证通过。

## 下一步候选

按价值排序，做之前先判断是否需要计划与新需求条目：

1. **把 I²C 提到 400 kHz**：100 kHz 软 I²C 下 200 Hz 采样约占 40% CPU，
   是界面刷新与 FFT 的主要竞争者。ICM-20608 支持 400 kHz，改半周期即可，
   但要在示波器/逻辑分析仪上确认时序。
2. **TF 卡落盘与掉电续写**：FAT32 + 4 KB 块 + CRC + 序号，是 datalogger 的原始目标；
   推迟到现在是因为功能链路刚打通。开工前先补需求条目。
3. **按键的物理确认**：界面状态机已用软件自检验证，真实按键（GPIO + 消抖）
   和界面观感仍需人看一次。
4. **加速度零偏标定**：移植 Zephyr 侧 `dl_cal.c`，静止时估计零偏并扣除。
5. **W25Q64 + littlefs** 作为配置与小文件的第二存储（目前配置在内部 Flash）。

这些都不改变现有需求条目；开工时按[开发规范](../docs/standards/development.md)判断
是否需要新需求条目或计划。
