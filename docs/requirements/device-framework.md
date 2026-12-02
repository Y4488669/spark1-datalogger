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
- DEV-01.4 `DEVICE_GET(id)` 能在编译期取到设备指针，`device_get_binding("名字")` 能按名字取到，
  名字不存在时返回 `NULL`。
- DEV-01.5 `device_is_ready()` 在设备 `init` 成功返回 `true`，`init` 未执行或失败返回 `false`；
  失败原因保存在 `state.init_res` 里，取返回值的正值。

### DEV-02 分级初始化

状态：已实现。

设备按级别初始化，级别与 uC/OS-II 的启动顺序对应，而不是在 `main()` 里手写调用顺序。

- DEV-02.1 定义了三个级别：`DEVICE_LEVEL_PRE_KERNEL`（不依赖内核对象）、
  `DEVICE_LEVEL_POST_KERNEL`（可用 `OSInit()` 建的对象）、`DEVICE_LEVEL_APPLICATION`
  （启动调度器之前）。
- DEV-02.2 `device_init_level(level)` 只初始化该级别的设备，按级别内优先级从低到高执行。
- DEV-02.3 同一设备重复初始化不产生副作用：`init` 只执行一次，再次调用返回而不重复执行。
- DEV-02.4 初始化失败的设备不影响后续设备继续初始化。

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

不使用 devicetree，硬件实例写在 `device/board/devices.c` 的常量表里。

- DEV-05.1 端口、引脚、有效电平只出现在 `device/board/devices.c` 与 `BSP/led.h`、`BSP/key.h`，
  驱动源文件里不出现具体引脚号。
- DEV-05.2 设备之间的引用用 `DEVICE_GET()` 在编译期解析，不经过运行时查找。

### DEV-06 与原 BSP 共存

状态：已实现。

`BSP/` 暂时保留，LED 的输出改由 led 设备驱动，按键仍走 `BSP/key.c`；
两者的引脚定义必须一致。

- DEV-06.1 上电后 LED 的显示行为与加框架之前相同：红、蓝、红蓝同亮、全灭依次切换。
- DEV-06.2 `BSP/led.h` 与 `device/board/devices.c` 里的引脚号和有效电平一致。
- DEV-06.3 框架提供的 LED 输出与按键控制（模式、速度、暂停）同时可用。

证据：[运行时自检](../../tools/verify.sh)、[静态检查](../../tools/check-static.sh)。

## 质量需求

### DEV-07 框架本身的验证不依赖板子

状态：已验证。

- DEV-07.1 注册顺序可以在构建产物里核对：`.z_device` 段非空，设备按
  `(level, prio)` 排列，符号地址递增。
- DEV-07.2 检查驱动代码里没有手写 `struct device` 字面量，所有实例都经由 `DEVICE_DEFINE()`。
- DEV-07.3 检查驱动源文件里不出现 `GPIO_PIN_n` 与端口宏，引脚只写在配置表。

证据：[静态检查](../../tools/check-static.sh)。

## 当前边界

- 不做 devicetree、Kconfig、电源管理、设备依赖图（`deps`）、延迟初始化、运行时增删设备。
- 只提供 `gpio` 与 `led` 两个子系统，串口等外设后续再加。
- 设备 API 不保证线程安全，并发访问由调用者用 uC/OS-II 的互斥量保护。
