# 星火一号 uC/OS-II 三传感器数据记录仪

星火一号（STM32F407ZGTx）上的 uC/OS-II 固件：板载三颗 I²C 传感器持续采样
（ICM-20608 加速度/陀螺 200 Hz、AP3216C 光照/接近 10 Hz、AHT21 温湿度 1 Hz），
结果同时去三个地方——四页实时界面、115200 串口采集卡、板载 W25Q64 掉电安全日志。

- **整机说明**（分层、启动顺序、任务、数据通路、内存、验证矩阵、要改功能动哪几处）：
  [项目说明书](docs/manual.md)
- 起点是野火 STM32F103（Cortex-M3）的 uC/OS-II 单任务 LED 例程，移植到 Cortex-M4F
  后一路演进；LED 演示那一版已随项目收尾删除，git 历史里可查
- 构建系统：**CMake + Ninja + arm-none-eabi-gcc**

- 当前知识：[知识入口](docs/INDEX.md)
- 开发与接续：[开发入口](dev/INDEX.md)
- Agent 约束：[AGENTS.md](AGENTS.md)
- 行为变化记录：[CHANGELOG.md](CHANGELOG.md)

## 分支

本仓库有两条长期分支，用途不同：

| 分支 | 用途 |
|---|---|
| `main` | 自己的项目，长期演进的功能与设计 |
| `lab` | 学校实验课，按实验指导书做的演示与验证代码 |

共享部分（移植层、板级、构建脚本）在 `main` 上改，再合进 `lab`；
实验课代码不回合并 `main`。边界与操作规则见[开发规范](docs/standards/development.md#分支)。

## 硬件

| 项目 | 参数 |
|---|---|
| 主控 | STM32F407ZGTx，Cortex-M4，168MHz（HSE 8MHz 经 PLL）|
| Flash / RAM | 1024 KB @ `0x08000000` / 128 KB @ `0x20000000` |
| RGB LED | 共阳、低电平点亮：PF12 红，PF11 蓝 |
| 按键 | 低电平有效：PC0 KEY0/LEFT，PC1 KEY1/DOWN，PC4 KEY2/RIGHT，PC5 WK_UP/UP |
| 调试 | 板载 ST-Link（SWD）|

## 按键

| 按键 | 功能 |
|---|---|
| KEY0 (LEFT) | 切换 LED 模式：流水 / 红闪 / 蓝闪 / 红蓝交替 / SOS |
| KEY1 (DOWN) | 加快，延时 -100ms（最小 100ms）|
| KEY2 (RIGHT) | 变慢，延时 +100ms（最大 1000ms）|
| WK_UP (UP) | 暂停 / 继续 |

## 快速开始

需要 `cmake` 3.20 以上、`ninja`、`arm-none-eabi-gcc`。工具链不在 PATH 里时用
`-DARM_TOOLCHAIN_DIR=<工具链 bin 目录>` 指定。

```bash
cmake --preset Debug
cmake --build --preset Debug
cmake --build --preset flash        # 用 ST-Link 烧写
./tools/verify.sh build/Debug/spark1_datalogger.elf   # 运行时自检，需要板子已连接
python3 tools/dl_acquire.py --seconds 10           # 串口收实时流
python3 tools/log_dump.py --seconds 45             # 取板载 Flash 里的日志
```

成功时 `build/Debug/spark1_datalogger.hex` 存在，`verify.sh` 最后打印
`==> 全部通过`。失败时的排查顺序见[排障手册](docs/guides/troubleshooting.md)。
完整命令与说明在[构建与烧写](docs/guides/build-and-flash.md)。

## 验证

```bash
python3 scripts/wiki/wiki.py verify --root .
```

它运行 `docs/wiki.json` 的 `verify` 里登记的命令：文档检查 `check` 与构建 `build`，
都不需要板子。依赖硬件的运行时自检 `tools/verify.sh` 单独运行，原因见
[开发规范](docs/standards/development.md)。

## 目录

```
AGENTS.md                  Agent 约束与任务路由
docs/                      当前知识：需求、设计、规范、指南、决策记录
dev/                       路线图与待处理项
scripts/wiki/              ProjectWiki 提供的文档检查工具（勿改）
app/                       应用层：采样任务、四页界面、协议、日志、FFT、入口
board/                     这块板子：时钟、节拍、按键、设备实例表、串口、LCD 总线
core/                      基础设施：初始化引擎（SYS_INIT、级别、排序）、CRC32
device/                    设备框架 + gpio/led/i2c/spi/sensor/display/flash 驱动
uCOS-II/Source/            内核，保持原样（Micrium）
uCOS-II/Ports/             移植层：os_cpu_a.S、含 FPU 上下文保存
vendor/stm32/              ST 的 CMSIS + HAL 包（第三方，不改）
cmake/  CMakeLists.txt     构建（产物一个：spark1_datalogger）
.clangd                    编辑器（clangd）用的编译数据库位置
tools/                     上位机脚本与验证脚本
```

文档系统由 [ProjectWiki](https://github.com/TIIEHenry/ProjectWiki) 提供。
工具的命令、配置、固定写法和开发流程见 `scripts/wiki/` 下的
`README.md`、`reference.md`、`formats.md`、`workflow.md`。

## 许可

分三部分，全文见 [LICENSE](LICENSE)：

| 范围 | 许可 |
|---|---|
| `app/` `board/` `core/` `device/` `tools/` `docs/` 与构建脚本（本工程自己写的） | MIT |
| `uCOS-II/Source/`（Micrium uC/OS-II V2.91） | Micrium，All Rights Reserved —— **不在 MIT 内**，随野火例程带入，仅供学习，商用/再分发需向 Micrium 授权 |
| `vendor/stm32/`（ST HAL + CMSIS） | BSD-3-Clause |
