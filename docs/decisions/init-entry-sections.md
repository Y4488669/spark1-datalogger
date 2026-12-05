# 决策：用 init entry 段统一初始化排序

状态：当前有效。范围：`device/init.h`、`device/init.c`、`.z_init` 段。
对应需求：DEV-02、DEV-08。

## 问题与约束

上一版把"设备"和"初始化顺序"合成一件事：设备对象直接放进
`.z_device_<级别>_P_<优先级>_<设备名>` 段，靠段名排序决定初始化顺序。
这带来两个问题。

第一，**非设备的初始化排不进去**。时钟、SysTick、按键端口这些不属于任何设备，
只能留在 `BSP_Init()` 里按书写次序调用，"顺序由结构保证"这条性质只覆盖了一半。

第二，**设备对象同时承担两个职责**：既要在初始化时按顺序被调用，又要在运行时
被遍历和按名字查找。前者要求顺序，后者要求稳定，混在同一个段里以后加设备容易互相牵制。

约束：uC/OS-II 没有 Zephyr 的内核启动流程，`OSInit()` 与 `OSStart()` 之间是唯一
能创建内核对象的位置，级别划分必须体现这一点；不使用 Kconfig，不加延迟初始化。

## 决定与理由

照搬 Zephyr `kernel/init.c` + `include/zephyr/init.h` 的做法，把两件事分开：

1. **设备对象**放 `.z_device_<设备名>`，只保证连续，顺序不参与初始化。
2. **初始化**统一成 `struct init_entry { int (*init_fn)(void); }`，放进
   `.z_init_<级别>_P_<优先级>_SUB_<子优先级>_` 段。`SYS_INIT()` 直接注册函数；
   `DEVICE_DEFINE()` 生成一个 `return device_init(&dev);` 的包装函数再注册。
3. 链接脚本按级别分段，每级内用 `_P_?_` / `_P_??_` / `_P_???_` 三组 glob 分别排序，
   让 1/2/3 位数的优先级按数值排（Zephyr `CREATE_OBJ_LEVEL` 的同一手法）。
   **段名末尾必须带条目名**：否则同一 (级别, 优先级) 的所有条目段名相同，
   链接器对同名输入段保持链接顺序，顺序就取决于源文件与链接顺序，
   "同优先级按名字排序"这条约定不再成立（`dev_i2c2`/`dev_i2c3` 就曾经因此反序）。
4. 运行期用一个指向各级起始符号的数组，第 N 级就是 `[levels[N], levels[N+1])` 一整段，
   逐个调用 `init_fn`。引擎不知道、也不需要知道哪一条来自设备。

级别定为五个而不是 Zephyr 的六个：`EARLY`、`PRE_KERNEL_1`、`PRE_KERNEL_2` 在
`OSInit()` 之前；`POST_KERNEL` 在 `OSInit()` 之后（互斥量、信号量、任务可用了）；
`APPLICATION` 在 `OSStart()` 之前。没有 SMP，因此不需要 Zephyr 的第六级。

`BSP_Init()` 先改名 `Board_Init()`（只跑 `OSInit()` 之前的级别），后来连它一起删掉：
现在 `main()` 只有一个 `for` 循环跑完全部五级，
原来的四步初始化各自变成一条 `SYS_INIT`。

## 与 Zephyr 的一处故意偏离

Zephyr 的 `struct init_entry` 有两个字段：`init_fn` 与 `dev`，`z_sys_init_run_level()`
里判断 `entry->dev != NULL` 就调 `do_device_init()`。它需要这个字段是为了 tracing
（`sys_trace_sys_init_enter/exit`）、电源管理（`DEVICE_FLAG_INIT_DEFERRED` 跳过延迟设备）
和用户态对象初始化。本工程这三样都没有。

因此 entry 只保留 `init_fn`，设备通过包装函数接入。代价与收益：

| | 照 Zephyr（带 `dev`） | 本工程（包装函数） |
|---|---|---|
| 一条 entry | 8 字节 | 4 字节 |
| 每个设备额外代码 | 0 | 一个 16 字节的包装函数（`-Og`）|
| 当前 9 条 entry / 4 个设备 | 基准 | 约 +20 字节 ROM |
| `core/init` 是否认识 `struct device` | 是 | **否** |

20 字节换掉一条反向依赖边，值得：`core/` 因此可以原样复用到没有设备模型的地方
（例如以后的日志、工作队列），而 `device/` 只是它的一个用户。

## 影响与退出条件

收益是"初始化顺序"彻底数据化：加一步初始化只写一行 `SYS_INIT`，不用找调用点、
不用和同事约定先后。顺序可以在构建产物里核对（`tools/check-static.sh` 读
`.z_init` 段符号，检查时钟 → 节拍 → GPIO → LED）。`main()` 也变短了，只剩
`EARLY` → … → `APPLICATION`（逐级跑完）→ `OSStart()`。`OSInit()` 本身也是
`PRE_KERNEL_1` 级的一条注册条目（优先级 5，时钟之后、节拍之前），任务创建在
`APPLICATION` 级。

代价有三条。一是每个设备多占一条 init entry（8 字节 ROM）。二是同一优先级内按段名字典序
排列，那是稳定顺序但不该用来表达依赖，所以优先级要留出间隔（本工程用 0/10/20/30/40）。
三是 `SYS_INIT` 的级别参数是单词而不是枚举，写错单词不会报错，只会被链接脚本漏掉；
`tools/check-static.sh` 用白名单检查这五个单词。

退出条件：如果以后引入第二个 RTOS 或需要同一份代码在不同板子上用不同初始化顺序，
再评估是否需要 Zephyr 那样把级别做成 Kconfig 可配。

## 现行约束与入口

- 机制实现：`core/init.h`、`core/init.c`（与 `device/` 平级，不依赖设备模型）
- 链接脚本：`STM32F407ZGTx_FLASH.ld` 的 `.z_init` 段
- 注册点：`board/board.c`（板级四步）、`board/devices.c`（四个设备）、`app/app.c`（互斥量）
- 需求：[DEV-02](../requirements/device-framework.md#dev-02-按级别执行设备初始化)、
  [DEV-08](../requirements/device-framework.md#dev-08-统一初始化引擎coreinit)
- 被替代的结论：[设备框架决策](device-framework.md) 里"只用一个输出段"一节
