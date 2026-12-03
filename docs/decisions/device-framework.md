# 决策：设备框架采用链接器段注册

状态：当前有效。范围：`device/` 目录。对应需求：DEV-01、DEV-02、DEV-05。

**部分被替代**：本文「只用一个输出段，不复制 Zephyr 的双段结构」一节的结论已由
[用 init entry 段统一初始化排序](init-entry-sections.md) 替代——现在设备对象与
init entry 分成两段，`SYS_INIT()` 与设备共用同一套排序。其余结论（链接器段注册、
放弃静态注册表与代码生成、用 C 配置表代替 devicetree、`struct device` 字段划分）仍然有效。

## 问题与约束

工程原来把 LED 与按键直接写在 `BSP/` 里：`BSP/led.h` 用宏操作 `GPIOC`/`GPIOF` 寄存器，
初始化散在 `BSP_Init()` 中。外设一多，调用点会各自操作寄存器，初始化顺序也靠人记。
需要一个设备模型：新增外设时只写驱动，初始化顺序由结构保证。

参考对象是 Zephyr 的 device 模型。它的做法是：`const struct device` 放进 `.z_device` 段，
链接脚本排序，`DEVICE_DEFINE()` 同时生成一个 init entry 按 `(level, prio)` 再排一次，
实例来自 devicetree。约束是本工程没有 devicetree、没有 Kconfig，内核是 uC/OS-II 而不是
Zephyr 内核，全工程 `-mfloat-abi=soft`，链接脚本由本仓库自己维护。

## 决定与理由

**注册走链接器段。** 设备结构体定义带 `__attribute__((section(...)))`，段名编码
`级别 + 优先级 + 设备名`。链接脚本用三个 glob 分别匹配 1 位、2 位、3 位优先级
（`_P_?_*`、`_P_??_*`、`_P_???_*`），使字典序等于数值序——这是 Zephyr
`CREATE_OBJ_LEVEL` 用的同一手法。每个级别一段 glob 序列，保证级别优先于优先级。

**只用一个输出段，不复制 Zephyr 的双段结构。** Zephyr 把"设备列表"和"init entry 列表"
分成两个段：前者用于遍历设备，后者用于按级别初始化。本工程只保留 `.z_device_*` 一段，
按 `(level, prio)` 排好；遍历全部设备直接走整个段，初始化某一级别走该级别的子区间。
代价是设备对象里不再有独立的 init entry，因此需要为每个级别导出一对起止符号
（`__device_level1_start/end` 等）。收益是少一层间接、少一个结构体，调试时看到的顺序
就是初始化顺序。

**放弃的两个方案。** 一是静态注册表（手写 `const struct device *const dev_table[]`）：
简单，但新增设备要改中心文件，正是要消灭的耦合。二是 CMake 扫源码生成注册表：
等于自己实现半个 devicetree 生成器，维护成本高于收益。

**目录按子系统分层，对齐 Zephyr 的 drivers/<class>/ 结构。**
`device/device.{h,c}` 与 `device/init.{h,c}` 是框架核心；每个子系统一个目录
（`device/gpio/`、`device/led/`），子系统 API 头文件与它的驱动放在同一目录；
本板实例放 `board/devices.c`，位置相当于 Zephyr 里由 devicetree 生成的那一层。驱动实现放在子系统目录下而不是框架根，
是为了让"一个子系统加它的所有驱动"能整目录查看，新增外设时不必在框架根目录里翻找。

**用 C 配置表代替 devicetree。** `board/devices.c` 里用常量表写端口、引脚、有效电平，
设备之间用 `DEVICE_GET()` 在编译期取地址。这样保留了 devicetree 最关键的性质——
硬件描述与驱动代码分离、引用在编译期解析——而不需要 dts 工具链。
另外 `device.c` 只遍历段，不解析任何文本。

**`struct device` 保留 Zephyr 的字段划分。** `config` 与 `api` 指向只读数据，
`state` 与 `data` 指向可写数据。这条不依赖任何基础设施，直接决定了多实例的 RAM 开销。

**不加的东西。** 电源管理、`deps` 依赖图、延迟初始化、运行时增删设备、`__subsystem`
的 syscall 包装层。它们在 Zephyr 里由内核特性和用户态需求驱动，本工程没有对应需求。

## 影响与退出条件

收益是新增设备零改动中心文件，初始化顺序由段排序保证，注册关系在构建产物里可以直接核对
（`tools/check-static.sh` 读 ELF 的 `.z_device` 段与符号顺序）。

限制有两条。一是段名依赖宏参是整数常量：`DEVICE_DEFINE()` 的 `level` 与 `prio`
必须写成不带后缀的整数，写成 `1u` 会得到 `.z_device_1u_...`，glob 匹配不到、
设备会被链接脚本漏掉。二是设备对象不可在运行时删除或重排。

改用 devicetree 或换成 Zephyr 时的退出条件：新增外设数量增长到配置表难以维护、
或者需要同一份驱动在不同板子上用不同实例组合时，评估引入 dts 与生成脚本；
那时本决策被替代，`DEVICE_DEFINE()` 的调用点改为由生成代码产出。

## 现行约束与入口

- 核心实现：`device/device.h`、`device/device.c`
- 子系统：`device/gpio/`、`device/led/`
- 链接脚本：`STM32F407ZGTx_FLASH.ld` 的 `.z_device` 段
- 配置表：`board/devices.c`
- 模块入口：[device/README.md](../../device/README.md)
- 需求：[设备框架](../requirements/device-framework.md)
- 使用位置：`app/app.c` 的 LED 输出、`app/main.c` 的分级初始化
