# 变更记录

按版本记录用户能感知的行为变化与升级注意事项。不记开发过程。

## 未发布

### 显示屏与条带画布

- 新增 `board/lcd.{h,c}`：ST7789V3 的板级部分——FSMC 引脚（AF12）、NE3 8 位 8080 总线、
  读写分开的两套时序（写 9/8、读 15/60 HCLK）、硬复位、背光、TE 脚。
- 新增 `device/display/`：
  - `display.h`：极简 display API（`display_write` / `display_fill`）
  - `st7789v.c`：初始化序列、窗口设置、像素写入；`st7789v_te_enable()` 打开 TE 输出
  - `gfx.c` + `font5x7.h`：条带画布（16 行 = 7.7 KB）+ 5×7 字体，移植自 Zephyr 侧
    `dl_gfx.c` / `dl_font5x7.h`。不做整屏帧缓冲（240×240 RGB565 要 115 KB）
- `board/devices.c` 注册 `dev_lcd`（PRE_KERNEL_2/40）；`vendor` 补
  `stm32f4xx_hal_sram.c` 与 `stm32f4xx_ll_fsmc.c`（星火一号 SDK 的同代版本）
- 新增 `samples/lcd_test` 与 `tools/verify-lcd.sh`

真板实测（2026-11-30）：TE 60 个脉冲/秒（面板确实在 60 Hz 刷新）；全屏填色 13376 µs
（74 fps）；条带画布一整页 21251 µs（47 fps）；驱动无错误。

升级注意：
- 这块板子的 LCD **读通路不成立**（读回恒定在 0x80 附近，`RDDID` 每次都不一样），
  不要依赖读回值；用 TE 引脚的脉冲数判断面板是否在跑。
- Zephyr 板级 DTS 只列了 D0-D7，但 SDK 把 D0-D15 都配了；FSMC 用 8 位模式即可。
- Zephyr 的 `mipi_dbi_stm32_fmc` 只支持 16 位总线，与板级 DTS 的 8 位配置冲突，
  不能把 Zephyr 侧当作"已验证"的参考。
- `snprintf` 会拉进 newlib 的 printf（链接报 dangerous relocation），自检固件里手写格式化。

### 采样任务与时序（200 / 10 / 1 Hz）

- 新增 `app/sampler.{h,c}`：三个采样任务（ICM-20608 200 Hz、AP3216C 10 Hz、AHT21 1 Hz）
  与最低优先级的样本输出任务。样本经 `OSQ`（深度 32）交给输出任务，输出任务每 50 ms
  抽干队列、每 500 ms 打印一行汇总。采样任务里不打印。
- 周期用 DWT 周期计数器做绝对截止时间：剩余 >1.5 ms 时 `OSTimeDly` 粗睡（留 1 ms 余量），
  最后不到 1 ms 忙等。实测周期 4999..5000 µs，唤醒迟到 125..261 ns。
- 新增 `board/dwt.{h,c}`：时间基准只有一份，软 I²C 改为共用它。
- `Delay_Ms()` 改为弱符号 `Delay_Ms_Os()` 挂内核后端：`app/os_glue.c` 在
  `OSRunning` 为真时用 `OSTimeDly`，启动阶段仍 `HAL_Delay`。
- `app/os_cfg.h` 打开 `OS_Q_EN`；`app/app_cfg.h` 重排优先级：采样任务 2/3/4、
  LED 6、按键 7、输出 8；互斥量 PIP 用 1（I²C2 事务）与 5（控制块）。
- 新增 `tools/verify-sampler.sh`；`tools/verify.sh` 的 `OSTaskCtr` 期望值改为 8。

升级注意：
- `OSQPost()` 只保存指针。投递栈上局部变量的地址会让消费者读到被覆盖的数据，
  必须用落地缓冲（`app/sampler.c` 里的环形池）。
- 不要把 AHT21 的 90 ms 转换等待放进共享的 I²C 锁里，否则 200 Hz 任务会被拖到 90 ms。
- DWT 的微秒计数 25.6 秒回绕一次，测周期要用周期数相减。

### AP3216C 与 AHT21 驱动

- 新增 `device/sensor/ap3216c.{h,c}`：光照/红外/接近。**逐寄存器读 6 个数据寄存器**——
  这颗片的自动递增突发读会返回全 0 或把同一个字重复三次；接近量剥掉 bit15 的物体检测
  标志后输出 0..1023。输出是原始计数，还没做 lux 标定。
  真板实测：未遮挡 `als≈1100..1216 / prox≈0..12`，手盖住后 `als≈0..84 / prox` 峰值 `911`；
  物体检测标志位实测一直为 0，判断遮挡只能看 `prox` 数值。
- 新增 `device/sensor/aht21.{h,c}`：`0x71` 读状态 → 标定位没置时依次尝试 `0xBE`（AHT21）
  与 `0xE1`（AHT10）→ `0xAC 33 00` 触发 → 等 90 ms → 读 7 字节，忙则再等 40 ms。
  内部整数运算（毫摄氏度、ppm 湿度）。
- 新增 `board/delay.{h,c}`：统一 `Delay_Ms()`。现在是 `HAL_Delay`，等采样任务写出来后
  改成"OSRunning 则 OSTimeDly"，所有驱动不用动。
- `board/devices.c` 注册 `dev_ap3216c`（I²C2 @0x1E，PRE_KERNEL_2/20）、
  `dev_aht21`（I²C3 @0x38，PRE_KERNEL_2/30）。
- `samples/sensor_read` 扩展成读三颗；`tools/verify-sensor.sh` 增加 DL-05/DL-06 检查。
- 静态检查修正：`device/` 的引脚检查原先会把寄存器位域 `(1u << 14)` 误判成引脚。

### ICM-20608 六轴 IMU 驱动

- 新增 `device/sensor/icm20608.{h,c}`：接 sensor v1（`sample_fetch` 一次突发读 14 字节，
  `channel_get` 输出 m/s²、rad/s、°C）。量程与低通来自实例配置（加速度 4g、陀螺 500 dps、
  `DLPF_CFG=3`、`SMPLRT_DIV=0`），WHO_AM_I 与 datasheet 不符只记录不失败。
- `board/devices.c` 注册 `dev_icm20608`（I²C2 @0x68），级别 **PRE_KERNEL_2**：
  它只依赖 `HAL_Delay` 与 I²C，放 `POST_KERNEL` 的话裸机自检固件初始化不到
  （`Board_Init()` 不执行 `POST_KERNEL`）。
- 新增 `samples/sensor_read/` 与 `tools/verify-sensor.sh`。
- `Log_Printf` 的补零宽度修正：`%03ld` 原先只输出 `7`，重写了 `fmt_unsigned`。
- 升级注意：`ICM20608` 设备的上板实测 WHO_AM_I 为 `0xAF`（datasheet 是 `0xAE`），
  手上这颗不是原厂标识但读数正常。

### 串口日志、软 I²C 与 sensor 子系统

- 新增串口日志：USART1（ST-Link 虚拟串口，PA9/PA10，115200 8N1），中断 + 2 KB 环形缓冲，
  `Log_Printf()` 只做格式化与入队，缓冲满则丢弃计数，不阻塞调用者。
  初始化注册在 `PRE_KERNEL_1` 级，`OSInit()` 之前即可打印。
- 新增 `i2c` 子系统与软（位翻转）I²C 驱动：`dev_i2c2`（PF1/PF0）与 `dev_i2c3`（PE0/PE1），
  100 kHz，开漏 + 上拉，半周期用 DWT 忙等（事务期间不让出 CPU）。
  提供 `i2c_reg_read_byte`/`i2c_reg_write_byte`/`i2c_burst_read`/`i2c_probe`/`i2c_scan`。
- 新增 `sensor` 子系统（只做 Zephyr 的 v1：`sensor_sample_fetch` + `sensor_channel_get`），
  含 `struct sensor_value` 与整数单位换算（m/s²→mg、rad/s→0.1 度/秒）。
- `gpio` 子系统新增 `GPIO_OPEN_DRAIN` 标志，STM32 驱动映射到 `GPIO_MODE_OUTPUT_OD`。
- 新增 `samples/bus_scan/` 与 `tools/verify-bus.sh`：扫描两条 I²C 总线并打印，
  真板实测 I2C2 = `0x10 0x1e 0x68`、I2C3 = `0x38`。
- 升级注意：`vendor` 补了 `stm32f4xx_hal_uart.c`，`board/stm32f4xx_hal_conf.h` 打开了
  `HAL_UART_MODULE_ENABLED`；`CMakeLists.txt` 把 `app/stm32f4xx_it.c` 拆成 `IT_SOURCES`，
  裸机自检固件（`bus_scan`、`bringup_led`）不再链接 uC/OS-II。

### 改用硬件浮点

- 编译选项从 `-mfloat-abi=soft` 改为 `-mfloat-abi=hard -mfpu=fpv4-sp-d16`；
  移植层 PendSV 现在保存/恢复 `S16-S31`，`OSTaskStkInit` 为每个任务预留那 16 字，
  `board/board.c` 在 `EARLY` 级使能 FPU 与懒惰压栈。
- 任务栈帧从 16 字涨到 34 字（约 +72 字节/任务），每次切换多 16 次 VFP 存取。
- **升级注意**：硬浮点与软浮点固件不能混链，切换后必须删掉旧构建目录重新配置：
  `rm -rf build/Debug && cmake --preset Debug`。
- **升级注意**：任务代码里不要用 `double`——`fpv4-sp-d16` 只有单精度，且 `double`
  会破坏移植层保持的 8 字节栈对齐假设。
- 新增 `-DSPARK1_HARD_FLOAT=OFF` 可退回软件浮点（用于排查移植层问题）。
- 新增 `samples/fpu_context/` 与 `tools/verify-fpu.sh`：两个任务各维护 8 个浮点状态，
  跨 `OSTimeDly` 往返后校验和必须不变，用来在真板上证明浮点上下文保存正确。

### 目录结构重排

- **升级注意**：`APP/` 与 `USER/` 合并为 `app/`（应用层：任务、`main.c`、中断、配置头）。
- **升级注意**：`Drivers/` 改名为 `vendor/stm32/`，明确它是 ST 的第三方包，与自己的
  `device/` 区分开；`vendor/**` 已加入文档检查的排除范围。
- **升级注意**：`tests/bringup_led.c` 改名为 `samples/bringup_led/bringup_led.c`——
  它是对照固件不是测试，`tests/` 目录已删除。
- **升级注意**：`Drivers/` 改名后，`#include "stm32f4xx_hal.h"` 等包含路径不变
  （靠 `-Ivendor/stm32/STM32F4xx_HAL_Driver/Inc`），但 CMake 里自定义路径的地方要同步。

### 初始化机制与板级层重构

- 初始化改由 init entry 段统一排序（照 Zephyr `kernel/init.c`）：`SYS_INIT()` 与设备
  共用 `.z_init_<级别>_P_<优先级>` 段，级别为 `EARLY` / `PRE_KERNEL_1` / `PRE_KERNEL_2` /
  `POST_KERNEL` / `APPLICATION`。加一步初始化只写一行 `SYS_INIT`，不用改调用点。
- **升级注意**：初始化引擎在 `core/init.{h,c}`，不在 `device/` 下。它不认识 `struct device`，
  `struct init_entry` 只含一个函数指针；设备由 `DEVICE_DEFINE()` 生成的包装函数接入。
  代码里 `#include "device/init.h"` 要改成 `#include "core/init.h"`。
- 级别不再写在设备对象上：设备对象只负责遍历与查找，顺序由 init entry 决定。
- **升级注意**：`BSP/` 目录已删除，板级代码移到 `board/`（`board.c`、`clock.c`、`key.c`、
  `devices.c`、`stm32f4xx_hal_conf.h`）。按旧路径引用会找不到文件。
- **升级注意**：`BSP_Init()` 改名 `Board_Init()`，`SysTick_init()` 不再是公开函数，
  `App_Init()` 已由 `POST_KERNEL` 级别的一条 init entry 取代（不再需要显式调用）。
- **升级注意**：`BSP/led.h` 的 `LED_R()`/`LED_B()`/`LED1~3()` 宏已随文件删除，
  LED 输出请用 `device/led.h` 的 `led_on()`/`led_off()`。
- `device_get_binding()` 语义与 Zephyr 对齐：只返回已初始化成功的设备，
  空名字返回 `NULL`（原先只比名字，可能返回未就绪的设备）。

### 设备框架

- 新增设备模型：设备用 `DEVICE_DEFINE()` 注册到链接器段 `注册`，初始化按
  `PRE_KERNEL`/`POST_KERNEL`/`APPLICATION` 三级执行，不再靠 `main()` 里的手写调用顺序。
- 新增 `gpio` 与 `led` 两个子系统；板载 RGB LED 的输出改由 led 设备驱动
  （`dev_led_red` / `dev_led_blue`），显示行为不变。
- 目录按子系统分层：`device/gpio/`、`device/led/` 各放子系统 API 与驱动，
  `device/board/` 放本板实例；改接线只改 `device/board/devices.c`（`BSP/led.h` 同步）。
- 升级注意：`BSP_Init()` 不再初始化 LED 端口，LED 引脚由设备框架接管；
  `BSP/` 的 LED 相关代码是过渡状态，计划删除，新代码请用 `device/led.h` 的 `led_on()`/`led_off()`。
- 升级注意：`CMakeLists.txt` 的头文件路径新增了项目根目录，`device/` 里的头文件
  用 `#include "device/xxx.h"` 的限定路径引用，避免与 `BSP/led.h` 同名冲突。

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
