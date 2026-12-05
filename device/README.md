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
├── led/                      led 子系统
│   ├── led.h                   子系统 API：led_on / led_off
│   ├── led_gpio.h              驱动的实例配置类型 + 导出的 api/init
│   └── led_gpio.c              基于 gpio 的 led 驱动
├── i2c/                      i2c 子系统
│   ├── i2c.h                   子系统 API：write / read / reg_* / burst / probe / scan
│   ├── i2c.c                   通用事务（建在驱动的 write/read 之上）
│   ├── i2c_gpio.h              软 I²C 驱动的实例配置类型 + 导出的 api/init
│   └── i2c_gpio.c              位翻转驱动（开漏 + 上拉，DWT 忙等半周期）
├── spi/                      spi 子系统
│   ├── spi.h                  子系统 API：write / transceive（片选由驱动自己拉）
│   └── spi_stm32.c            STM32F4 驱动（HAL 阻塞收发，按 PCLK1 分频）
├── flash/                    SPI NOR Flash
│   └── w25q.h/.c              W25Q64（8 MB）：页写、4 KB 擦除、JEDEC ID
├── display/                  display 子系统
│   ├── display.h              子系统 API：display_write / display_fill
│   ├── st7789v.h/.c           ST7789V3 驱动（8080 8 位并口，FSMC NE3）
│   ├── gfx.h/.c               条带画布（16 行）+ 5×7 字体，不做整屏帧缓冲
│   └── font5x7.h              ASCII 0x20-0x7e 位图字体
└── sensor/                   sensor 子系统（只做 Zephyr 的 v1）
    ├── sensor.h                 子系统 API：sample_fetch / channel_get / sensor_value
    ├── sensor.c                 整数单位换算（m/s²→mg、rad/s→0.1 度/秒）
    ├── icm20608.h/.c            ICM-20608 六轴 IMU（I²C2 @0x68）
    ├── ap3216c.h/.c             AP3216C 光照/红外/接近（I²C2 @0x1E）
    └── aht21.h/.c               AHT21 温湿度（I²C3 @0x38）
```

传感器驱动只实现 `sample_fetch` 与 `channel_get`，量程/低通/采样率放在实例配置里
（`board/devices.c`）。理由与省略项见[决策](../docs/decisions/sensor-api-v1.md)。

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
- `tools/verify-log.sh`：记录 + 从板载 Flash 导出日志并校验（需要板子）

## 当前限制

- 没有 devicetree 与 Kconfig，硬件实例只能在 `board/devices.c` 里改
- 没有 `device_deinit()`，设备只能初始化一次
- 没有电源管理、设备依赖图、延迟初始化、运行时增删设备
- 没有 PWM，`set_brightness` 只按 0/非 0 处理
- sensor 只有 v1，没有 `attr_set`/`attr_get`（量程不能运行时改）、没有 `trigger_set`
  （不用数据就绪中断），也没有 v2 的 rtio 异步流式接口
- 传感器驱动的等待用 `Delay_Ms()`（当前是 `HAL_Delay` 忙等）。等采样任务写出来要改成
  让出 CPU 的延时，见 `board/delay.h`

### 注册写在文件末尾

一个文件往启动序列里插的条目，全部集中在文件末尾，用一段
`/* ---- 注册 ---- */` 接住，按 (级别, 优先级) 顺序排；函数定义处不夹 `SYS_INIT`。
好处是"这个文件参与了启动的哪几步"一眼可见，也不会出现同一条注册被放在
两个不相干函数之间、改一处忘一处的情况。

`board/devices.c` 是唯一的例外：`DEVICE_DEFINE()` 必须紧贴它所引用的
`*_config` 与实例结构体，搬到末尾要给十几个结构体写前置声明，反而更难读。
那个文件里只把**非设备条目**（板级引脚之类）放末尾。
