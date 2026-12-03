# device

星火一号固件的设备框架：设备对象、init entry 排序、`gpio` 与 `led` 两个子系统。

设备模型与它的驱动在这里；与设备无关的初始化引擎在 `core/`；
这块板子特有的（时钟、按键、设备实例表）在 `board/`。
布局与职责划分对齐 Zephyr 的 `drivers/` + `include/zephyr/drivers/` + devicetree 三层。

设计取舍见[设备框架决策](../docs/decisions/device-framework.md)与
[init entry 决策](../docs/decisions/init-entry-sections.md)，
需求与验收条件在[设备框架需求](../docs/requirements/device-framework.md)。

## 目录

```
core/                        初始化引擎（不属于设备框架）
├── init.h / init.c            init entry、初始化级别、SYS_INIT()、分级执行

device/
├── device.h / device.c       设备对象、DEVICE_DEFINE()、就绪判断、名字查找
├── gpio/                     gpio 子系统
│   ├── gpio.h                  子系统 API：gpio_pin_configure / set / get
│   ├── gpio_stm32.h            驱动的实例配置类型 + 导出的 api/init
│   └── gpio_stm32.c            STM32F4 驱动
└── led/                      led 子系统
    ├── led.h                   子系统 API：led_on / led_off
    ├── led_gpio.h              驱动的实例配置类型 + 导出的 api/init
    └── led_gpio.c              基于 gpio 的 led 驱动
```

实例配置表在 `board/devices.c`，位置相当于 Zephyr 里由 devicetree 生成的那一层。

## 两层职责

| 层 | 文件 | 负责 |
|---|---|---|
| 设备对象 | `.z_device_<设备名>` 段 | 运行时遍历设备、按名字查找、`device_is_ready()` |
| 初始化 | `.z_init_<级别>_P_<优先级>_SUB_<子优先级>_` 段 | 执行顺序，设备与 `SYS_INIT` 混排 |

两层的边界在依赖方向上：`device/device.h` 包含 `core/init.h`，反向没有。
`struct init_entry` 只有一个 `int (*)(void)`，设备由 `DEVICE_DEFINE()` 生成的包装函数
（`return device_init(&dev);`）接入，所以初始化引擎不认识 `struct device`。
与 Zephyr 在这一点的差异和字节代价见[init entry 决策](../docs/decisions/init-entry-sections.md#与-zephyr-的一处故意偏离)。

## 初始化级别

| 级别 | 在 uC/OS-II 里的位置 | 能用的东西 |
|---|---|---|
| `EARLY` | 最早 | 寄存器 |
| `PRE_KERNEL_1` | `OSInit()` 之前 | HAL、时钟 |
| `PRE_KERNEL_2` | `OSInit()` 之前 | 同上（留给需要分两段的场合）|
| `POST_KERNEL` | `OSInit()` 之后 | 互斥量、信号量、任务 |
| `APPLICATION` | `OSStart()` 之前 | 以上全部 |

同一级别内按优先级（数值小的先执行）；**优先级要拉开间隔**（本工程 0/10/20/30/40），
因为同一优先级内是按段名字典序排的，那只是稳定顺序，不能用来表达依赖。

## 契约

| 约定 | 内容 |
|---|---|
| 只读与可写分开 | `config`/`api` 指向 ROM，`state`/`data` 指向 RAM |
| 段名常量 | `level` 必须是五个级别单词之一，`prio` 必须是不带后缀的整数常量 |
| 取设备 | 编译期用 `DEVICE_GET(id)`；只有必须按名字取时才用 `device_get_binding()` |
| 名字查找 | `device_get_binding()` 只返回已就绪的设备，名字为空或未就绪返回 `NULL` |
| 引脚 | 只写在 `board/`；`device/` 的驱动实现里不出现端口与引脚号 |
| 错误码 | 用 `errno.h` 的负值：驱动未实现 `-ENOTSUP`，参数非法 `-EINVAL`，重复初始化 `-EALREADY` |
| 头文件引用 | 一律用限定路径：`#include "device/gpio/gpio.h"`、`#include "core/init.h"` |
| 线程安全 | API 不保证线程安全，并发由调用者用 uC/OS-II 的互斥量保护 |

## 新增一个子系统或驱动

1. 建 `device/<子系统>/`，放子系统 API 头文件（`<子系统>.h`），里面是 `xxx_driver_api`
   与 `static inline` 包装函数
2. 同一目录放驱动 `<子系统>_<芯片/方式>.c`，把实例配置结构体与导出的 `xxx_api`、
   `xxx_init()` 写进 `<子系统>_<芯片/方式>.h`
3. 在 `board/devices.c` 里加一条 `DEVICE_DEFINE()`，级别与优先级按上面的规则选
4. 需要给应用用的设备，在 `board/devices.h` 里加 `DEVICE_DECLARE()`

不需要修改 `device/device.c`、`device/init.c`，也不需要维护任何注册表。

## 新增一步非设备的初始化

```c
#include "core/init.h"

static int my_step(void) { /* ... */ return 0; }
SYS_INIT(my_step, PRE_KERNEL_1, 15);
```

放在哪个级别由它依赖什么决定：用到 HAL 与寄存器放 `PRE_KERNEL_*`，
需要互斥量或任务放 `POST_KERNEL`。

## 验证

- `tools/check-static.sh`：读 ELF 的 `.z_device` 与 `.z_init` 段，核对设备数、
  各级起止符号、级别起始地址递增、时钟 → 节拍 → GPIO → LED 的顺序，
  以及驱动里没有手写设备字面量、没有引脚宏（不需要板子）
- `tools/verify.sh`：读各设备的 `state.initialized`、各级 init entry 数量（需要板子）

## 当前限制

- 没有 devicetree 与 Kconfig，硬件实例只能在 `board/devices.c` 里改
- 没有 `device_deinit()`，设备只能初始化一次
- 没有电源管理、设备依赖图、延迟初始化、运行时增删设备
- 没有 PWM，`set_brightness` 只按 0/非 0 处理
