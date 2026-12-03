# 星火一号 uC/OS-II LED 与按键演示

把野火 **STM32F103（Cortex-M3）** 的 uC/OS-II 单任务 LED 例程，移植到
**星火一号 STM32F407ZGTx（Cortex-M4）**，构建系统用 **CMake + Ninja + arm-none-eabi-gcc**，
并扩展为两个任务加互斥量：LED 效果任务与按键任务。

效果：默认红(PF12) → 蓝(PF11) → 红蓝同亮 → 全灭，各 500ms 循环；
四个板载按键切换模式、调节速度、暂停/继续。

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
./tools/verify.sh                   # 运行时自检，需要板子已连接
```

成功时 `build/Debug/spark1_ucos_ii_led.hex` 存在，`verify.sh` 最后打印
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
app/                       应用层：任务、入口、中断、配置头
board/                     这块板子：时钟、按键、设备实例表、HAL 配置
core/                      基础设施：初始化引擎（SYS_INIT、级别、排序）
device/                    设备框架（device/init）+ gpio/led 子系统
uCOS-II/Source/            内核，保持原样
uCOS-II/Ports/             移植层：os_cpu_a.S 等
vendor/stm32/              ST 的 CMSIS + HAL 包（第三方，不改）
samples/bringup_led/       对照固件：纯 HAL 点灯，排查用
cmake/  CMakeLists.txt     构建
.clangd                    编辑器（clangd）用的编译数据库位置
tools/verify.sh            运行时自检
```

文档系统由 [ProjectWiki](https://github.com/TIIEHenry/ProjectWiki) 提供。
工具的命令、配置、固定写法和开发流程见 `scripts/wiki/` 下的
`README.md`、`reference.md`、`formats.md`、`workflow.md`。

## 许可

- uC/OS-II 内核：Micrium（原例程自带，仅学习使用）
- ST HAL / CMSIS：BSD-3-Clause
- 板级与应用代码：本工程
