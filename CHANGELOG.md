# 变更记录

按版本记录用户能感知的行为变化与升级注意事项。不记开发过程。

## 未发布

### 按键控制

- 新增四个板载按键的控制：KEY0 切换 LED 模式，KEY1/KEY2 调节步进间隔，WK_UP 暂停或继续。
  按键为低电平有效，带 20ms 软件消抖，只在按下沿触发。
- LED 行为从单一流水扩展为五种模式（流水、红闪、蓝闪、红蓝交替、SOS）。
- 升级注意：`APP/app_cfg.h` 的 `STARTUP_TASK_PRIO`、`STARTUP_TASK_STK_SIZE` 已改名为
  `LED_TASK_PRIO`、`LED_TASK_STK_SIZE`；新增 `KEY_TASK_*` 与 `CTRL_MUTEX_PRIO`。
  按旧名字写的代码需要同步改名。
- 升级注意：互斥量优先级必须高于（数值小于）所有使用它的任务，现为 3。写成更低优先级的数值
  会导致 `OSMutexPend()` 锁泄漏并使任务自锁死，详见 `docs/guides/troubleshooting.md`。

## 1.0.0

### 移植到星火一号

- 工程从野火 STM32F103（标准外设库、Keil）移植到星火一号 STM32F407ZGTx（HAL、CMake）。
  构建方式变为 `cmake --preset Debug` 加 `cmake --build --preset Debug`，产物为
  `spark1_ucos_ii_led.elf/.hex/.bin`。
- 系统时钟由 72MHz 改为 168MHz，内核节拍仍为 SysTick 1ms。
- LED 从三个独立引脚（PC3/PC4/PC5）改为板载共阳 RGB 的两路：PF12 红、PF11 蓝，低电平点亮。
- 移植层 `os_cpu_a.asm`（Keil 语法）改写为 `os_cpu_a.S`（GNU as），uC/OS-II 内核源码未改动。
- 全工程以 `-mfloat-abi=soft` 编译，不使用硬件浮点。
- 新增 `tools/verify.sh`，用调试器读取寄存器与内核变量做运行时自检。
- 升级注意：源码文件编码从 GBK 改为 UTF-8。
