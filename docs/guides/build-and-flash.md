# 构建与烧写

范围：本仓库的构建、烧写与运行时自检。状态：当前有效。
核对：agent:pi，2026-11-29。复核期限：2027-05-29。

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
`spark1_ucos_ii_led.elf`、`.hex`、`.bin` 和 `bringup_led.*`（对照固件）。
构建结束会打印 `FLASH`、`RAM`、`CCMRAM` 的占用。

## 烧写

```bash
cmake --build --preset flash          # 普通连接烧写
cmake --build --preset flash-ur       # 复位状态下烧写，SWD 连不上时用
cmake --build build/Debug --target probe        # 只读芯片信息，确认 SWD 通不通
cmake --build build/Debug --target flash-bringup # 烧对照固件
```

也可以直接用命令行工具：

```bash
STM32_Programmer_CLI -c port=SWD -w build/Debug/spark1_ucos_ii_led.hex -v -rst
```

板子上电后运行的是最后烧入的固件。观察 LED 的行为前先确认烧写输出的
`Download verified successfully` 与 `MCU Reset`。

## 运行时自检

```bash
./tools/verify.sh build/Debug/spark1_ucos_ii_led.elf
```

脚本用 `mode=HotPlug` 挂到运行中的目标上读寄存器与变量，不复位板子，
逐项打印实际值和期望值，全部通过时退出码为 0。它需要 `STM32_Programmer_CLI`
和已连接的 ST-Link，因此**没有登记进 `verify`**：`verify` 只运行不依赖硬件的
文档检查与构建。烧写后是否通过检查以本脚本的输出为准。

对照固件 `samples/bringup_led/bringup_led.c` 不跑 uC/OS-II，只用 HAL 点灯。怀疑问题出在内核时先烧它，
区分板级问题与移植层问题，用法见[排障手册](troubleshooting.md)。

## 常见操作

改 LED 效果或按键行为后依次执行：

```bash
cmake --build --preset Debug
cmake --build --preset flash
./tools/verify.sh
```

构建失败先看 `build/Debug/spark1_ucos_ii_led.map` 与编译输出的第一条错误；
烧写失败按[排障手册](troubleshooting.md)而不是反复重试。
