# device

星火一号固件的设备模型：框架核心、`gpio` 与 `led` 两个子系统，以及本板的实例表。

布局对齐 Zephyr（`include/zephyr/drivers/<class>.h` + `drivers/<class>/<class>_<vendor>.c` +
devicetree）：每个子系统一个目录，子系统的 API 与它的驱动放在一起；本板实例单独一层。

设计取舍见[设备框架决策](../docs/decisions/device-framework.md)，
需求与验收条件在[设备框架需求](../docs/requirements/device-framework.md)。

## 目录

```
device/
├── device.h / device.c       框架核心：struct device、DEVICE_DEFINE()、分级初始化
├── gpio/                     gpio 子系统
│   ├── gpio.h                  子系统 API：gpio_pin_configure / set / get
│   ├── gpio_stm32.h            驱动的实例配置类型 + 导出的 api/init
│   └── gpio_stm32.c            STM32F4 驱动
├── led/                      led 子系统
│   ├── led.h                   子系统 API：led_on / led_off
│   ├── led_gpio.h              驱动的实例配置类型 + 导出的 api/init
│   └── led_gpio.c              基于 gpio 的 led 驱动
└── board/                    本板实例表（相当于 Zephyr 里 devicetree 的位置）
    ├── devices.h               板级设备声明，给应用用
    └── devices.c               端口、引脚、有效电平的常量表
```

分层：

```
应用（APP/）
   │  led_on(DEVICE_GET(dev_led_red), 0)
   ▼
led/led.h        子系统 API
   ▼
led/led_gpio.c   驱动：把逻辑通道换成 gpio 调用，处理 active_low
   ▼
gpio/gpio.h      子系统 API
   ▼
gpio/gpio_stm32.c  驱动：HAL_GPIO_*
   ▼
board/devices.c  只提供"哪个端口、哪个引脚"
```

## 职责

- 框架核心：设备对象、注册到链接器段、按级别初始化、就绪判断、名字查找
- `gpio`：配置方向与上下拉、读写电平
- `led`：按逻辑通道亮灭，是否低电平点亮由实例配置决定
- `board/`：这块板子上有什么设备、接在哪个引脚

不负责：电源管理、设备依赖图、运行时增删设备、devicetree、Kconfig、线程安全
（并发由调用者用 uC/OS-II 的互斥量保护）。

## 契约

| 约定 | 内容 |
|---|---|
| 只读与可写分开 | `config`/`api` 指向 ROM，`state`/`data` 指向 RAM |
| 级别 | `PRE_KERNEL`（`OSInit()` 前）、`POST_KERNEL`（`OSInit()` 后）、`APPLICATION`（`OSStart()` 前）|
| 段名 | `.z_device_<级别>_P_<优先级>_<设备名>`；`level` 与 `prio` 必须是不带后缀的整数常量 |
| 取设备 | 编译期用 `DEVICE_GET(id)`；只有必须按名字取时才用 `device_get_binding()` |
| 引脚 | 只写在 `board/devices.c`；驱动实现里不出现端口与引脚号 |
| 错误码 | 用 `errno.h` 的负值：驱动未实现 `-ENOTSUP`，参数非法 `-EINVAL` |
| 头文件引用 | 一律用限定路径 `#include "device/gpio/gpio.h"`，避免与 `BSP/` 的同名头文件混淆 |

## 新增一个子系统或驱动

1. 建 `device/<子系统>/`，放子系统 API 头文件（`<子系统>.h`），里面是 `xxx_driver_api`
   与 `static inline` 包装函数
2. 同一目录放驱动 `<子系统>_<芯片/方式>.c`，把实例配置结构体与导出的 `xxx_api`、
   `xxx_init()` 写进 `<子系统>_<芯片/方式>.h`
3. 在 `device/board/devices.c` 里加一条 `DEVICE_DEFINE()`
4. 需要给应用用的设备，在 `device/board/devices.h` 里加 `DEVICE_DECLARE()`

不需要修改 `device/device.c`，也不需要维护任何注册表。

## 源码与测试

| 文件 | 内容 |
|---|---|
| `device.h` / `device.c` | 设备对象、注册宏、分级初始化、查找 |
| `gpio/` | gpio 子系统与 STM32F4 驱动 |
| `led/` | led 子系统与基于 gpio 的驱动 |
| `board/` | 星火一号的实例配置表 |

验证：

- `tools/check-static.sh`：读 ELF 的 `.z_device` 段，核对设备数、段边界符号、级别排序、
  优先级顺序；检查驱动里没有手写设备字面量、没有引脚宏（不需要板子）
- `tools/verify.sh`：读各设备的 `state.initialized` 确认初始化成功（需要板子）

## 当前限制

- 没有 devicetree 与 Kconfig，硬件实例只能在 `board/devices.c` 里改
- 没有 PWM，`set_brightness` 只按 0/非 0 处理
- 段名依赖整数常量：写成 `1u` 会导致设备被链接脚本漏掉，见决策记录
