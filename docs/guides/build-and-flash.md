# 构建与烧写

范围：本仓库的构建、烧写与运行时自检。状态：当前有效。
核对：agent:pi，2026-11-30。复核期限：2027-05-30。

环境前提是 `cmake` 3.20 以上、`ninja`、`arm-none-eabi-gcc`，以及用于烧写的
`STM32_Programmer_CLI` 与一块接好的星火一号板。工具链不在 PATH 里时用
`ARM_TOOLCHAIN_DIR` 指定到 `bin` 目录。本机可用 STM32CubeCLT 自带的
`GNU-tools-for-STM32/bin` 与 `STM32CubeProgrammer/bin`。

## 配置与构建

```bash
cmake --preset Debug                        # 产物在 build/Debug
cmake --build --preset Debug
```

`Release` 预设产出 `-O2` 版本。构建完成后在 `build/<预设>/` 下生成
`spark1_datalogger.elf`、`.hex`、`.bin`（主固件）以及各个自检/对照固件。

一次构建会产出四个固件，按用途分开：

| 目标 | 用途 | 需要板子 |
|---|---|---|
| `spark1_datalogger` | **主固件**：三传感器采样 + 四页界面 + 配置 + 频谱 + 采集卡 + 板载日志 | 是 |
| `led_demo` | LED/按键演示（最小内核 + 任务 + 互斥量，UOS-01~04 的验收入口） | 是 |
| `bus_scan` | 扫描两条软 I²C 总线并打印，验证串口与 I²C | 是 |
| `fpu_context` | 浮点上下文自检（两个任务跨 `OSTimeDly` 校验 float 状态） | 是 |
| `sensor_read` | 经 sensor v1 接口读三颗传感器（ICM-20608、AP3216C、AHT21），串口打印并把读数留在 RAM | 是 |
| `lcd_test` | 显示屏自检：填色、条带画布、TE 计数、帧时间 | 是（能看见屏更好） |
| `spark1_datalogger` | datalogger 应用：三传感器采样 + 三页界面 + 四键 | 是 |
| `cfg_test` | 配置持久化自检：追加写、CRC、坏记录回退、写满擦除（**会清掉最后 128 KB**） | 是 |
| `flash_test` | W25Q64 自检：JEDEC ID、扇区擦除、页写读回、日志层撕裂块续写 | 是 |
| `bringup_led` | 纯 HAL 点灯的对照固件，不含 uC/OS-II | 是 |

构建单个目标：`cmake --build build/Debug --target <目标名>`。

**浮点模式。** 默认 `-DSPARK1_HARD_FLOAT=ON`（`-mfloat-abi=hard -mfpu=fpv4-sp-d16`），
移植层保存 `S16-S31`。排查"是不是移植层的问题"时可以退回软件浮点对照：

```bash
cmake -B build/soft -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/arm-none-eabi.cmake \
      -DSPARK1_HARD_FLOAT=OFF
```

硬浮点与软浮点的目标文件不能混链，**切换模式必须换构建目录**，不要在原目录里改开关。
理由见[硬浮点决策](../decisions/hard-float-abi.md)。
构建结束会打印 `FLASH`、`RAM`、`CCMRAM` 的占用。

## 烧写

```bash
cmake --build --preset flash          # 普通连接烧写
cmake --build --preset flash-ur       # 复位状态下烧写，SWD 连不上时用
cmake --build build/Debug --target probe        # 只读芯片信息，确认 SWD 通不通
cmake --build build/Debug --target flash-bringup # 烧对照固件
cmake --build build/Debug --target probe          # 只读芯片信息，确认 SWD 通不通

# 自检固件没有对应的 flash 目标，直接用 CLI 烧：
STM32_Programmer_CLI -c port=SWD -w build/Debug/bus_scan.hex -v -rst
STM32_Programmer_CLI -c port=SWD -w build/Debug/fpu_context.hex -v -rst
STM32_Programmer_CLI -c port=SWD -w build/Debug/sensor_read.hex -v -rst
STM32_Programmer_CLI -c port=SWD -w build/Debug/lcd_test.hex -v -rst
STM32_Programmer_CLI -c port=SWD -w build/Debug/cfg_test.hex -v -rst
STM32_Programmer_CLI -c port=SWD -w build/Debug/flash_test.hex -v -rst
```

也可以直接用命令行工具：

```bash
STM32_Programmer_CLI -c port=SWD -w build/Debug/spark1_datalogger.hex -v -rst
```

板子上电后运行的是最后烧入的固件。观察 LED 的行为前先确认烧写输出的
`Download verified successfully` 与 `MCU Reset`。

## 运行时自检

```bash
./tools/verify.sh build/Debug/spark1_datalogger.elf
```

脚本用 `mode=HotPlug` 挂到运行中的目标上读寄存器与变量，不复位板子，
逐项打印实际值和期望值，全部通过时退出码为 0。它需要 `STM32_Programmer_CLI`
和已连接的 ST-Link，因此**没有登记进 `verify`**：`verify` 只运行不依赖硬件的
文档检查与构建。烧写后是否通过检查以本脚本的输出为准。

三个自检固件对应三个脚本，都要先烧对应 ELF 再读：

| 固件 | 脚本 | 看什么 |
|---|---|---|
| `spark1_datalogger.elf` | `./tools/verify.sh` | 时钟、节拍、内核状态、设备（主固件） |
| `led_demo.elf` | `./tools/verify.sh` | 同上 + LED 四态输出（这个固件才有 LED 任务） |
| `spark1_datalogger.elf` | `./tools/verify-sampler.sh` | 采样任务速率、周期抖动、队列丢样 |
| `bus_scan.elf` | `./tools/verify-bus.sh` | 两条 I²C 总线上的器件地址 |
| `fpu_context.elf` | `./tools/verify-fpu.sh` | 浮点上下文保存是否正确 |
| `sensor_read.elf` | `./tools/verify-sensor.sh` | 三颗传感器读数（需板子静止） |
| `lcd_test.elf` | `./tools/verify-lcd.sh` | TE 脉冲数、填色/画布耗时 |
| `spark1_datalogger.elf` | `./tools/verify-ui.sh` | 页面刷新、单页耗时、按键状态机、采样零丢样、配置恢复 |
| `spark1_datalogger.elf` | `./tools/verify-fft.sh` | FFT 峰值 bin/幅度、计算耗时、实时频谱 |
| `spark1_datalogger.elf` | `./tools/verify-acquire.py` | 采集卡端到端（帧率、CRC、断号、时间戳）|
| `cfg_test.elf` | `./tools/verify-cfg.sh` | 配置存储四项（含坏记录回退与写满擦除） |
| `flash_test.elf` | `./tools/verify-flash.sh` | W25Q64 与日志层（含撕裂块续写） |
| `spark1_datalogger.elf` | `./tools/verify-log.sh` | 板载日志记录 + 串口导出端到端 |

⚠️ 脚本用 ELF 里的符号地址去读 RAM，**必须和板上实际烧的固件一致**。用主固件的符号去读
自检固件的内存会得到一堆看似失败的读数（`OSRunning=0`、设备未初始化等），这是读错位、
不是固件坏了。

`tools/verify.sh` 需要真板；不依赖板子的部分在 `python3 scripts/wiki/wiki.py verify --root .`
里跑（文档检查、构建、静态检查）。

板载日志导出（datalogger 固件；PC 发 `'D'` 触发，板子把 Flash 里的块按 512 B 切片发出来）：

```bash
python3 tools/log_dump.py --seconds 45     # 导出到 /tmp/spark1_log.bin 并校验
./tools/verify-log.sh                      # 记录 + 导出端到端验证
```

导出期间采样流会暂停（否则 2 KB 串口缓冲被填满，导出等不到空间），
8 MB 全量导出按 115200 约 12 分钟。

采集卡接收（datalogger 固件会把样本打成帧发到这个串口）：

```bash
python3 tools/dl_acquire.py --seconds 10      # 收 10 秒并统计
python3 tools/verify-acquire.py               # 端到端验证（会自己复位板子）
```

⚠️ 验证脚本先开串口再复位板子——USB CDC 没有流控，板子先跑起来的话
6.6 KB/s 的样本流会把 ST-Link 的缓冲灌满，丢掉开头一大段。

串口查看（`bus_scan`、以及以后主固件的日志）：板载 ST-Link 虚拟串口
`/dev/ttyACM0`，115200 8N1。**先开串口再复位板子**——USB CDC 没有流控，
主机打开端口之前发出去的字节会丢。推荐 `tio /dev/ttyACM0`。

对照固件 `tests/bringup_led/bringup_led.c` 不跑 uC/OS-II，只用 HAL 点灯。怀疑问题出在内核时先烧它，
区分板级问题与移植层问题，用法见[排障手册](troubleshooting.md)。

## 常见操作

改 LED 效果或按键行为后依次执行：

```bash
cmake --build --preset Debug
cmake --build --preset flash
./tools/verify.sh
```

构建失败先看 `build/Debug/spark1_datalogger.map` 与编译输出的第一条错误；
烧写失败按[排障手册](troubleshooting.md)而不是反复重试。
