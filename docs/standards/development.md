# 开发规范

范围：本仓库的代码修改、验证与写作。状态：当前有效。

## 修改与验证

改代码前明确目标、适用约束、实现入口和验证方式。小范围修复可以直接改并复用已有需求编号；
新增 LED 模式、按键功能这类行为变化，在同一次改动中更新[需求](../requirements/uos-led-demo.md)
条目，并在 `tools/verify.sh` 的对应检查项注释里写验收编号。
边界明确、没有契约变化也不需要交接时，不另建设计或计划。

本仓库有 `main`（自己的项目）与 `lab`（学校实验课）两条长期分支，规则见下面的「分支」一节。

**内核源码不改。** 适配板子只动 `uCOS-II/Ports/`、`board/`、`device/`、`core/`、`app/`
与构建脚本。
`uCOS-II/Source/` 的改动会破坏[UOS-06](../requirements/uos-led-demo.md#uos-06-内核源码保持原样)，
确实要改时先改需求并说明理由。

**板级、框架、基础设施分开。** `board/` 放这块板子特有的（时钟、按键、设备实例表），
`device/` 放设备模型与驱动（每个子系统一个目录），`core/` 放与设备和板子都无关的基础设施
（初始化引擎）。依赖方向只能 `board`/`device` → `core`，`core/` 不包含任何具体模块的头文件。
仓库没有 `BSP/` 层。

**新增外设走设备框架。** 在 `device/<子系统>/` 下放子系统 API 与驱动实现，
实例配置写在 `board/devices.c`，
用 `DEVICE_DEFINE()` 注册；不要新增手写的设备列表，也不要在驱动实现里写端口与引脚号。
`DEVICE_DEFINE()` 的 `level` 是五个级别单词之一，`prio` 是不带后缀的整数常量
（写成 `1u` 段名会匹配不到，条目会被链接脚本漏掉）。步骤见 [device/README.md](../../device/README.md)。

**初始化顺序靠注册，不靠调用次序。** 板级与设备的每一步初始化都用 `SYS_INIT()` 或
`DEVICE_DEFINE()` 注册，由级别与优先级决定顺序；不要在 `main()` 或某个 init 函数里
手写"先调 A 再调 B"。同一优先级内的顺序按段名字典序，那是稳定顺序但不能用来表达依赖，
需要先后就拉开优先级（本工程用 0/10/15/20/30/40）。同一优先级的条目按段名末尾的条目名
排序，所以条目名必须唯一——`SYS_INIT_NAMED` 就是为同名函数多次注册准备的。

**一个仓库可以有多个应用固件，共用板级/设备/内核。** 目前两个：

| 固件 | 入口 | 用途 |
|---|---|---|
| `spark1_datalogger`（**主固件**） | `app/main.c` + `app/sampler.c` + `app/ui.c` | 三传感器采样 + 四页界面 + 日志 |
| `led_demo` | `（已删除）main.c` + `（已删除）app.c` | LED/按键演示，UOS-01~04 的验收入口 |

`app/` 目前的模块：

| 文件 | 作用 | 用在哪个固件 |
|---|---|---|
| `main.c` / `app.c` | LED 效果 + 按键演示 | 主固件 |
| `datalogger_main.c` | datalogger 入口 | datalogger |
| `sampler.c` | 三个采样任务 + 样本输出任务（`OSQ`） | 两个都链接 |
| `ui.c` | 三页/四页界面与按键状态机 | datalogger |
| `fft.c` / `fastmath.c` | 1024 点 FFT、自带的 sin/cos/sqrt | 两个都链接 |
| `proto.c` | 采集卡帧协议 | 两个都链接（只有 datalogger 打开） |
| `log_store.c` | 板载 W25Q64 上的掉电安全追加日志 | 两个都链接（只有 datalogger 启用） |
| `os_glue.c` | `Delay_Ms` 的内核后端 | 两个都链接 |

新增应用时复制入口文件、在 `CMakeLists.txt` 里加目标，不要在已有入口里用宏切分支。
两个固件共用的模块（例如 `sampler.c`）连依赖也要共用：它的源文件放在
`APP_SOURCES`，被 datalogger 目标引用同一批文件，不要复制一份。

**慢操作要放在最低优先级的任务里。** 写 Flash（4 KB 块：擦除 54 ms + 页写约 32 ms）
与串口导出都会长时间占用调用者。现在 app 里任务优先级从高到低是
采样 2/3/4、界面 5、按键 7、输出 8、日志落盘 9。把 86 ms 的块擦写直接放在输出任务里
试过一次：队列溢出 4 帧、序号断号 14 次。做法是"环缓冲 + 最低优先级任务消费"。

**不要在 `app/` 里引入 newlib 的重型实现。** 本工程链接用 `--specs=nano.specs`：
`printf`/`snprintf` 会拉进整套格式化（链接报 dangerous relocation），
`sinf`/`cosf` 根本不存在。需要格式化就手写（`Log_Printf` 已有子集），
需要三角函数就用 `app/fastmath.h`。

**默认配置集中在配置头。** 任务优先级与栈大小只写在 `app/app_cfg.h`，
内核开关只写在 `app/os_cfg.h`，不要在调用处写死数值。

统一验证入口是：

```bash
python3 scripts/wiki/wiki.py verify --root .
```

它运行 `docs/wiki.json` 里登记的命令，任一命令退出码不为 0 就是失败。

| 改动范围 | 通过条件 |
|---|---|
| 只改文档 | `verify` 中的 `check` 通过 |
| `app/`、`board/`、`device/`、`core/`、`uCOS-II/Ports/`、构建脚本 | `verify` 通过（`check` 与 `build`）；有条件时再接板子跑 `./tools/verify.sh` |
| 板级配置（时钟、引脚、SysTick） | 上一行加 `./tools/verify.sh` 全部通过，并记录实际寄存器值 |

`tools/verify.sh` 需要 ST-Link 与已连接的板子，没有登记进 `verify`，因为它不满足
“无板环境也能跑完”。它不是可选项：改了板级行为就必须跑它，并按
[构建与烧写](../guides/build-and-flash.md)的顺序先烧后测。

已知失败要写明失败的检查、复现方式和退出条件，不能以“改动前就是这样”长期搁置。

## 运行环境与注释

代码注释写“为什么”，不写“是什么”。涉及硬件事实的地方要写依据，例如
“共阳接低电平点亮”“按下为低电平”这类容易记反的约定。

中文注释与文档统一用 UTF-8。原始例程是 GBK，导入时已转码；再从外部粘贴代码时注意编码。

## 编辑器与 .clangd

仓库根的 `.clangd` 只做一件事：告诉 clangd 编译数据库在 `build/Debug`。

`CMAKE_EXPORT_COMPILE_COMMANDS` 生成的 `compile_commands.json` 在
`build/<预设名>/` 下，而 clangd 自动查找只认源文件祖先目录里的
`compile_commands.json` 与 `build/compile_commands.json`；`build/Debug/` 比 `build/` 深一层，
所以不给配置就找不到。找不到时 clangd 不用任何编译参数，把 STM32F407 的源码当主机
x86_64 程序解析：没有 `-D STM32F407xx`、没有 `-I`，于是条件编译走错分支（编辑器里大片
代码发灰）、跳转跳到错误位置或报 `No locations found`、诊断报一堆假错误。

判断方法，不需要编辑器：

```bash
clangd --check=uCOS-II/Ports/os_cpu_c.c
```

正常时结尾是 `All checks completed, 0 errors`，且 `-triple` 为
`thumbv7em-none-unknown-eabi`；异常时开头有 `Failed to find compilation database`，
`-triple` 为 `x86_64-pc-linux-gnu`。

改 `CMakePresets.json` 的 `binaryDir`、或改用 `Release` 预设时，同步改 `.clangd` 里那一行，
否则编辑器看到的还是旧配置的解析结果。`.clangd` 属于构建/工具配置，不要当临时文件删除。

## 分支

仓库分成两条长期分支，用途不同，**不要把两类工作提错分支**：

| 分支 | 用途 | 内容边界 |
|---|---|---|
| `main` | 自己的项目 | 长期演进的功能、设计、重构。对外展示以它为准 |
| `lab` | 学校实验课 | 按实验指导书做的演示、验证性代码、实验报告用截图与结论 |

两条分支共享同一个移植结果（`uCOS-II/Ports/`、`board/`、构建脚本）和同一套文档系统。
改共享部分时先在 `main` 上做，再把 `main` 合进 `lab`，不要在 `lab` 上反向修改共享部分。

**实验课代码不进 `main`。** 实验代码是一次性的验证，按指导书要求写、能跑、能交就行，
不为它设计接口、不写需求条目；需要保留的结论写进实验记录。反过来，`main` 上的功能实现
也不考虑实验报告的格式要求。

确认当前在哪条分支：

```bash
git branch --show-current
```

在 `lab` 上结束时不要推送或合进 `main`，除非确实有共享部分的修复需要带回来。

## 协作

只暂存本次工作相关的文件，不清理其他人或其他 Agent 的未提交改动。
合并时两边都改过的文件做三方合并，不整份采用一边。

## 文档与工作记录

当前知识原位更新，历史交给 Git。整篇不再承担当前职责时才归档。

用户能感知的行为变化（LED 效果、按键功能、构建命令、烧写方式）写进
[`CHANGELOG.md`](../../CHANGELOG.md)，按版本分段，只写行为变化与升级注意事项。

排障经验写进[排障手册](../guides/troubleshooting.md)，不写进提交信息就算完；
提交信息只解释本次修复的理由。

验证记录用 `verify` 的输出，不手写命令结果与哈希。硬件的实际读数写在自检脚本的输出里，
引用时贴脚本输出，不复述。

## 写作

先写对象、条件和行为，再写理由。避免空泛评价、翻译腔和未解释的简称。
引用代码位置写相对路径，不写本机绝对路径。

需求条目的状态值、验收编号、核对行等固定写法以 `scripts/wiki/formats.md` 为准；
配置字段与规则名按名称在 `scripts/wiki/reference.md` 里搜索。
### 初始化条目一律写在文件末尾

`SYS_INIT()` / `DEVICE_DEFINE()` 集中放在定义它的文件末尾，按 (级别, 优先级) 排序，
函数定义处不夹注册语句。例外是 `board/devices.c` 的 `DEVICE_DEFINE()`：它紧贴
对应的 `*_config` 与实例结构体，搬走就要写一堆前置声明。

这条约定的用处不是美观：注册散落在函数之间时，读代码的人无法一眼确认"这个模块
参与了启动的哪几步"，同一条注册也容易被写上两次。

