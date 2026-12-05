# 需求：设备框架

范围：`device/` 目录与它的构建、验证方式。状态：当前有效。

## 使用者与场景

使用者是在这个工程上继续加外设的开发者，以及想知道一个设备模型怎么成立的学习者。
场景是：新增一个外设时只写驱动文件和一行配置，不改中心注册表；
排查问题时能按名字拿到设备、能判断它有没有初始化成功。

参考对象是 Zephyr 的 device 模型（`zephyr/include/zephyr/device.h`、`kernel/device.c`），
取舍记录在[设备框架决策](../decisions/device-framework.md)。

## 功能需求

### DEV-01 设备对象与注册

状态：已实现。

每个设备是一个 `const struct device`，包含名字、常量配置、可变状态、驱动 API 四项；
注册靠链接器段，不维护手写数组。

- DEV-01.1 `struct device` 至少有 `name`、`config`、`api`、`state`、`ops.init` 五个成员，
  且 `config` 与 `api` 指向只读数据。
- DEV-01.2 用 `DEVICE_DEFINE()` 定义的设备被放进 `.z_device_*` 输入段，链接脚本按
  初始化级别与级别内优先级排序，形成一个连续数组。
- DEV-01.3 新增设备只需要一个驱动源文件加一行 `DEVICE_DEFINE()`，不需要修改 `device.c` 或
  任何注册表。
- DEV-01.4 `DEVICE_GET(id)` 能在编译期取到设备指针；`device_get_binding("名字")` 只返回
  已经初始化成功的设备，名字不存在、名字为空串或设备未就绪时返回 `NULL`（与 Zephyr 一致）。
- DEV-01.5 `device_is_ready()` 在设备 `init` 成功返回 `true`，`init` 未执行或失败返回 `false`；
  失败原因保存在 `state.init_res` 里，取返回值的正值。

### DEV-02 按级别执行设备初始化

状态：已实现。

设备的初始化不再由 `main()` 手写调用顺序，而是注册成 init entry，由级别与优先级决定。

- DEV-02.1 定义五个级别，与 uC/OS-II 的启动顺序对应：`EARLY`、`PRE_KERNEL_1`、
  `PRE_KERNEL_2` 在 `OSInit()` 之前；`POST_KERNEL` 在 `OSInit()` 之后；`APPLICATION`
  在 `OSStart()` 之前。
- DEV-02.2 某一级的执行顺序由链接顺序决定：级别先比，级别内比优先级（数值小的先执行）。
- DEV-02.3 同一设备重复初始化不产生副作用：已初始化时 `device_init()` 返回 `-EALREADY`，
  不重复执行 `init`。
- DEV-02.4 一条初始化失败不影响后续条目继续执行，失败条数由 `sys_init_run_level()` 返回。

### DEV-03 gpio 子系统

状态：已实现。

- DEV-03.1 `gpio_pin_configure()` 支持输入、输出、上拉、下拉四种组合，非法组合返回负错误码。
- DEV-03.2 `gpio_pin_set()` 写电平时 `1` 为高、`0` 为低；`gpio_pin_get()` 读回同一电平。
- DEV-03.3 STM32F4 驱动初始化时使能对应端口的 AHB1 时钟。
- DEV-03.4 传入的设备 `api` 为空或缺少所需函数时，调用返回 `-ENOTSUP` 而不是崩溃。

### DEV-04 led 子系统建在 gpio 之上

状态：已实现。

- DEV-04.1 `led_on()`/`led_off()` 通过 `set_brightness` 实现，值大于 0 视为点亮。
- DEV-04.2 一个 led 设备可以管多个逻辑灯通道，通道号越界返回 `-EINVAL`。
- DEV-04.3 `active_low` 为真时，逻辑点亮对应引脚输出低电平（星火一号的 RGB 是共阳极）。
- DEV-04.4 led 设备只依赖 gpio 设备的 API，不直接操作寄存器。

### DEV-05 硬件实例用 C 配置表描述

状态：已实现。

不使用 devicetree，硬件实例写在 `board/devices.c` 的常量表里。

- DEV-05.1 端口、引脚、有效电平只出现在 `board/` 下的文件里，`device/` 的驱动源文件不出现具体引脚号。
- DEV-05.2 设备之间的引用用 `DEVICE_GET()` 在编译期解析，不经过运行时查找。

### DEV-06 与原有板级代码共存（已废止）

状态：已废止。

本条在设备框架刚建立、`BSP/` 尚未移除时有效：当时 LED 交给设备驱动、按键仍走 `BSP/key.c`，
要求两者引脚一致。`BSP/` 已按[DEV-09](#dev-09-板级层独立为-board) 拆成 `board/`，
本条的验收条件不再适用。「LED 显示行为不变」与「LED 输出与按键控制同时可用」
两条由 DEV-09 继续覆盖。

### DEV-08 统一初始化引擎（core/init）

状态：已实现。

时钟、节拍、板级端口这类不属于设备的初始化，不再写在某个函数的调用序列里。
初始化引擎放在 `core/`，与设备模型平级，不互相绑定。

- DEV-08.1 `SYS_INIT(fn, level, prio)` 把一条初始化注册进 `.z_init_*` 段，与设备共用同一套排序。
- DEV-08.2 `struct init_entry` 只含一个 `int (*)(void)`；设备由 `DEVICE_DEFINE()` 生成的
  包装函数接入引擎，引擎本身不判断"这是设备还是普通函数"。
- DEV-08.3 五个级别的起始符号都存在，且起始地址按级别递增。
- DEV-08.4 `SYS_INIT` 的级别参数只接受 `EARLY`、`PRE_KERNEL_1`、`PRE_KERNEL_2`、
  `POST_KERNEL`、`APPLICATION` 五个单词。
- DEV-08.5 启动入口只有一个循环：按 `EARLY` → `APPLICATION` 逐级执行，然后 `OSStart()`；
  入口里没有任何一条具体的初始化调用，顺序完全由注册的 (级别, 优先级) 决定。
- DEV-08.6 依赖方向只有 `device` → `core/init`：`core/init.h` 与 `core/init.c` 不包含
  `device/device.h`、不使用 `struct device`、不调用 `device_init()`。

证据：[静态检查](../../tools/check-static.sh)。

### DEV-09 板级层独立为 board/

状态：已实现。

`BSP/` 同时承担板级初始化、按键驱动和 LED 宏三层职责，现在拆开：与板子无关的进 `device/`，
与这块板子绑定的进 `board/`。

- DEV-09.1 端口与引脚只出现在 `board/devices.c` 与 `board/key.h`，`device/` 下不出现具体引脚号。
- DEV-09.2 仓库里没有 `BSP/` 目录，板级代码在 `board/`。
- DEV-09.3 按键引脚在 `board/key.h` 使用 `GPIOC`，与 `board/devices.c` 的 `GPIOC` 一致。
- DEV-09.4 上电后 LED 的显示行为不变：红、蓝、红蓝同亮、全灭依次切换。
- DEV-09.5 LED 输出与按键控制（模式、速度、暂停）同时可用。

证据：[静态检查](../../tools/check-static.sh)、[运行时自检](../../tools/verify.sh)。

## 质量需求

### DEV-07 框架本身的验证不依赖板子

状态：已验证。

- DEV-07.1 设备段非空且连续：`.z_device` 段长度等于设备数乘结构体大小，
  `__device_start` / `__device_end` 符号存在。
- DEV-07.2 检查驱动代码里没有手写 `struct device` 字面量，所有实例都经由 `DEVICE_DEFINE()`。
- DEV-07.3 检查驱动源文件里不出现 `GPIO_PIN_n` 与端口宏，引脚只写在配置表。

证据：[静态检查](../../tools/check-static.sh)。

## 当前边界

- 不做 devicetree、Kconfig、电源管理、设备依赖图（`deps`）、延迟初始化、运行时增删设备。
- 没有 `device_deinit()`：设备只能初始化一次，不支持反初始化。
- 只提供 `gpio` 与 `led` 两个子系统，串口等外设后续再加。
- 设备 API 不保证线程安全，并发访问由调用者用 uC/OS-II 的互斥量保护。
