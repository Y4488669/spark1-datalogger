# 排障手册

范围：本工程在星火一号上运行时遇到的症状与处理办法。状态：当前有效。
核对：agent:pi，2026-11-30。复核期限：2027-05-30。

每条按症状、判断依据、处理办法写。结论都来自本工程的实测，换板子或换工具版本后要重新核对。

## 调试器报 `Unable to get core ID`

**症状。** `STM32_Programmer_CLI -c port=SWD` 或 ST-LINK_gdbserver 报
`Error: Unable to get core ID` 或 `DEV_UNKNOWN_MCU_TARGET`，但 `Voltage` 仍能读到 3.2V 左右。

**判断。** 电压能读到说明 ST-Link 本体、供电与接线正常；`core ID` 读不出来说明
SWD 的 DP 层没有应答，属于链路状态问题，不是固件跑飞。程序跑飞时调试器通常仍能 halt 住核。

**处理。** 把 ST-Link 的 USB 拔掉再插上，然后重试。软件层手段都无效，不必试：
`mode=UR`（connect under reset）、降低 SWD 频率、对 USB 设备做 ioctl 复位都在本机试过且无效。
连续快速地 connect/disconnect 容易触发这个状态，脚本里读一次就断开比反复重连稳定。

## 读到的变量像上次运行的残留

**症状。** 用调试器读 `OSRunning` 是 1、`OSTaskCtr` 有值，但同时 `VTOR` 是 0、
`RCC->CFGR` 是 0（还在 HSI 16MHz）、`GPIOF->MODER` 全 0。看起来 OS 在跑，但时钟和外设都没配。

**判断。** `STM32_Programmer_CLI -c port=SWD` 默认**先复位再 halt**。
复位后 `.bss` 还没清零，读到的是上一次运行的 RAM 残留；`VTOR` 和 `RCC` 是复位默认值。
两者对不上就是这个原因。

**处理。** 读运行中的目标一律加 `mode=HotPlug`：

```bash
STM32_Programmer_CLI -c port=SWD mode=HotPlug -r32 <地址> <字节数>
```

用 `HotPlug` 时 `VTOR` 应为 `0x08000000`，`RCC->CFGR` 的 `SW` 与 `SWS` 应为 2。
`tools/verify.sh` 已按这个方式读。

## 读一次内存程序就不动了

**症状。** 连续采样 LED 状态，看到的状态一直是同一个，像卡住了。

**判断。** CLI 每次连接都会 halt 核，采样间隔越密，程序真正运行的时间越少。
状态不变是采样方式造成的，不是固件问题。

**处理。** 采样之间留出比动作周期更长的间隔（`tools/verify.sh` 用 0.7 秒对付 500ms 的相位），
或者改用不打断运行的判断依据，例如读 `OSTime` 的增量判断节拍、读 `OSTCBDly` 的递减判断任务在跑。

## OS 根本没有启动

**症状。** 烧写成功，但 LED 全灭；读 `OSRunning` 为 0、`OSTaskCtr` 为 0。

**判断。** 程序在 `OSStart()` 之前就停了。常见原因是初始化顺序错：
`OSMutexCreate()`、`OSSemCreate()` 这类对象创建依赖 `OSInit()` 建好的空闲链，
在 `OSInit()` 之前调用会返回 `OS_ERR_PEVENT_NULL`；如果代码在创建失败时死等，程序就停在那里。

**处理。** 现在的顺序是注册出来的，`main()` 只做"逐级跑完 + `OSStart()`"：

1. `PRE_KERNEL_1` 级优先级 5 的条目调 `OSInit()`（时钟之后、节拍之前）；
2. 创建互斥量、事件、任务这类依赖内核对象的条目注册在 `APPLICATION` 级；
3. 注册在 `PRE_KERNEL_*` 会拿到 `OS_ERR_PEVENT_NULL`，`OSStart()` 就不会被执行。

计数器类对象创建失败时，宁可返回非 0 让 `sys_init_run_level()` 记一笔，也不要静默继续。

## 互斥量把任务锁死

**症状。** 某个任务停住不动，读它的 TCB 得到 `OSTCBStat` 为 `0x10`（`OS_STAT_MUTEX`），
而互斥量的 `OSEventPtr` 指向它**自己**的 TCB，`OSEventCnt` 的低字节是它自己的优先级。

**判断。** 互斥量的 PIP 配置错了。`OSMutexCreate(prio)` 的 `prio` 必须**比所有使用该互斥量的任务优先级都高**
（数值更小）。否则 `OSMutexPend()` 里 `if (OSTCBCur->OSTCBPrio <= pip)` 成立，
它**已经把锁交出去**，却返回 `OS_ERR_PIP_LOWER`；调用方如果只在 `err == OS_ERR_NONE` 时才
`OSMutexPost()`，锁就永久泄漏，下一轮 Pend 时任务把自己堵死。

**处理。** 把 `CTRL_MUTEX_PRIO` 设成比用户任务都小的空号（本工程任务用 4、5，互斥量用 3），
并在源码里加编译期检查。`app/app.c` 顶部有对应的 `#error`，`app/app_cfg.h` 有规则说明。

## 节拍看起来不对

**症状。** 怀疑 1ms 节拍没生效，`OSTimeDlyHMSM()` 的实际延时不是设定的毫秒数。

**判断。** 直接读 `SysTick->LOAD`（`0xE000E014`）。168MHz 配 1kHz 时应为 167999。
再看 `SystemCoreClock` 变量是否为 168000000 左右。两者都对，节拍就是对的；
`tools/verify.sh` 还会用 1 秒内 `OSTime` 的增量交叉确认。

**处理。** `LOAD` 不对时检查 `SysTick_init()` 用的 `SystemCoreClock` 是否在
`SystemClock_Config()` 之后才被 `SystemCoreClockUpdate()` 更新，以及 PLL 是否真的生效
（`RCC->CFGR` 的 `SW` 与 `SWS` 为 2）。

## 自检脚本报一堆失败，但固件其实正常

**症状。** `tools/verify.sh`（或 `verify-bus.sh` / `verify-fpu.sh`）输出十几条 FAIL：
`OSRunning=0`、`OSTaskCtr=0`、设备 `initialized=0`、`delay_ms` 超出范围，但板子上的
LED 明明在闪。

**判断。** 脚本是按 **ELF 里的符号地址**去读 RAM 的。如果板上烧的不是这个 ELF
（例如上一步烧了 `bus_scan`，却拿 `spark1_datalogger.elf` 去读），读到的就是别的
固件的内存布局——每个符号都落在错误的位置，于是"全部失败"。

**处理。** 先确认板上烧的是哪个固件，再传对应的 ELF：

```bash
STM32_Programmer_CLI -c port=SWD -w build/Debug/spark1_datalogger.hex -v -rst
./tools/verify.sh build/Debug/spark1_datalogger.elf
```

一个交叉验证的办法：读 `VTOR`(0xE000ED08) 与 `.isr_vector` 的地址，或直接读该固件
独有的全局变量（例如 `bus_scan` 的 `g_bus_scan_done`），能判断板上到底是哪个固件。

## 串口输出是乱码或丢字节

**症状。** 串口收到乱码；或者日志偶发缺字符。

**判断与处理。** 本项目踩过两次：

1. `HAL_UART_Transmit_IT()` 只保存指针，真正发送在中断里完成。**不能把栈上局部变量的
   地址传给它**——函数返回后中断读到的是栈垃圾，表现为整条输出乱码。要用静态缓冲。
2. 启动下一字节前必须先判断"是否已有发送在进行"（`s_tx_busy`）。若先取走环形缓冲里的
   字节再调 `HAL_UART_Transmit_IT()`，而它返回 `HAL_BUSY`，那个字节就永久丢失。

另外，宿主机**先打开串口再复位板子**：USB CDC 没有流控，主机打开端口之前发出去的
字节会丢。

## `#if 宏` 静默取 0：功能"没打开"但编译毫无提示

**症状。** 把"开机打开采集卡"写成 `#if PROTO_ENABLE_AT_BOOT ... #endif`，编译干净通过，
但串口一帧都没有；同一个宏在别的文件里明明有值。

**原因。** `proto.c` 只 include 了 `app/proto.h`、`board/uart.h`，没有 include
`app/app_cfg.h`，于是宏未定义，`#if` 里的标识符按 C 标准**静默当作 0**。加上
`-Wundef` 会报警，但 vendor 的 HAL 头里有几百处未定义的 `USE_HAL_xxx_REGISTER_CALLBACKS`，
开了会淹掉真正有用的告警，所以本工程没开。

**处理。** 谁用宏谁负责 include 那个配置头；`#if` 分支的宏一律来自
`app/app_cfg.h`、`app/os_cfg.h` 这类明确 include 过的文件。改完先确认行为，
不要只看"编译通过"。

## 编译成功、烧写成功，但板上跑的还是旧固件

**症状。** 改了一处代码，`cmake --build` 通过、`STM32_Programmer_CLI -w ...hex` 也报 verified，
但改动的行为完全没有出现；用 `nm` 从 ELF 取符号地址读内存，读出来的值像是"整体错位 4 字节"
（比如 `post_fail` 读成 `overrun` 的值）。2026-12-05 在这上面查了半小时。

**原因。** `.hex` / `.bin` 是用 `add_custom_target` 生成的，不在默认构建图里：
`cmake --build --preset Debug` 只更新 `.elf`，`.hex` 停在昨天那次构建。
`stat` 一看就清楚——`.elf` 是 12:03，`.hex` 是前一天 23:16。

**处理。** 生成 hex/bin 必须挂成 `add_custom_command(TARGET ... POST_BUILD ...)`，
并且 `flash` 目标烧的是 `${HEX_FILE}` 而不是随手写的路径。怀疑烧错时先比时间戳：

```bash
stat -c '%n %y' build/Debug/spark1_datalogger.elf build/Debug/spark1_datalogger.hex
```

`.hex` 不新于 `.elf` 就一定烧的是旧固件，此时用 ELF 读内存得到的地址全是错的。

## 串口导出把样本队列卡满

**症状。** PC 端发 `'D'` 导出日志，脚本只读两秒就退出；之后 `投递失败`/`错过截止` 一路涨，
采样序号断号，界面还在刷新但采样停了。

**原因。** 导出当初写在**样本输出任务**里。导出每发 512 字节都要等串口环形缓冲腾地方，
几秒钟里这个任务抽不了队列，200 Hz 的生产者在 160 ms 内就把 32 深的队列灌满。
对端不收了更糟：每一片都等满 1 秒超时才放弃，一千多个块就是小时级卡死。

**处理。** 两条一起改：

- 导出移到最低优先级的日志任务（`Task_Log`），输出任务只管抽队列；
- 等串口空间的超时不再是"放过这一片"，而是**整次导出收手**（`g_log_dump_aborted` 计数）。

## 裸机自检固件里设备"未就绪"

**症状。** 自检固件（`bus_scan`、`sensor_read` 这类不启动 uC/OS-II 的程序）里
`device_is_ready()` 返回 0，对应的驱动日志一行都没有；同样的代码在主固件里一切正常。

**原因。** 驱动注册在 `APPLICATION`（或更高）级，而那个级别是 `main()` 里跑完启动序列才执行的
——裸机自检程序自己另有一套 `main()`，根本没跑那几级。

**处理。** 先判断这个驱动到底需不需要内核：

- 只用 `HAL_Delay()`、不调内核服务 → 注册到 `PRE_KERNEL_2`；
- 需要 `OSMutexCreate()` / `OSTimeDly()` 之类 → 只能在主固件里用。

**补充。** 项目收尾时自检固件已全部删除，现在只有主固件一个可执行文件。

## LCD 读回来的数据每次都不一样（或恒定 0x80）

**症状。** 读 ST7789 的 `RDDID`(0x04) 或 GRAM(`0x2E`)，读回值每次运行都不一样；
或者恒定在 `0x80`、`0x81` 附近。

**判断。** 恒定 `0x80` 是数据线浮空的典型特征（D7 上拉，其余悬空）。
这块板子的 `NOE` 接到了 FSMC，但读通路实际不成立，所以**不要依赖读回**。

**处理。** 用 TE（撕裂同步）引脚代替它做"面板真的在跑"的证据：发 `TEON`(0x35, 0x00)
之后，每刷完一帧 TE 会给一个脉冲，数一秒的脉冲应该接近面板帧率（60 Hz）。
本项目 `tests/lcd_test` 就是这么验的。

顺带两条 FSMC 经验：

- **读时序必须与写分开**（扩展模式，BTR 管读、BWTR 管写）。只配一套时，写没问题、
  读全错。模式 A 只有 `ADDSET`/`DATAST` 有意义，`ADDHLD`/`CLKDIV`/`DATALAT`/`BUSTURN`
  要置 0，设了非 0 反而更乱。

## 消息队列里取到的数据是乱的

**症状。** 用 `OSQPost()` 投递结构体后，消费者读到的字段时对时错、序号跳变，
甚至每次都是同一份旧数据。

**原因。** uC/OS-II 的消息队列**只保存指针**，不拷贝内容。如果把任务栈上局部变量的
地址投进去，函数返回或下一轮循环一跑，那块栈就被覆盖了，消费者读到的是垃圾。
本项目就是这么错的：消费侧序号几乎每帧都断号（2 秒 1401 次）。

**处理。** 给样本准备稳定的落地缓冲。与队列同深度的环形池最省事：

- 只有投递成功才推进写指针，所以在途样本数永远不超过队列深度，读写指针不会互相追上；
- "取槽 + 填写 + 投递"放在同一个临界区里，多生产者也不会抢同一个槽。

用"消费侧序号是否连续"来验证，比比较 `posted == consumed` 可靠——后者两个量不在同一
时刻读取，中间还会产生新样本。

## 采样周期被拉长到几十毫秒

**症状。** 200 Hz 采样任务的实测周期偶尔变成 90 ms 左右，`OS_ERR_TIMEOUT` 或错过截止
时间的计数增加。

**原因。** 某个低优先级任务**持着锁在睡**。本项目一开始让三颗传感器共用一把 I²C 锁，
而 AHT21 一次转换要等 90 ms：它在持锁期间 `OSTimeDly`，200 Hz 任务就在
`OSMutexPend` 上等了 90 ms。优先级继承只能解决"被中等优先级插队"，解决不了
"持锁者自己在睡"。

**处理。** 不要把慢外设的等待放进共享锁里。可以按总线分锁（AHT21 独占 I²C3，就不该
拿 I²C2 的锁），或者把"触发 / 等待 / 读取"拆成三步，只在真正的总线传输期间持锁。

## DWT 时间戳算出来的间隔是 42 亿微秒

**原因。** `DWT->CYCCNT` 是 32 位，168 MHz 下 25.6 秒回绕一次。用微秒值相减
（`now_us - prev_us`）在回绕时会得到一个巨大的无符号数。

**处理。** 用**周期数**相减再换算：无符号 32 位减法天然处理回绕。
`DWT_Micros` 这种"微秒时间戳"只适合做日志，不适合测间隔。

## AP3216C 读出来全是 0，或三个通道一样

**症状。** 光照、红外、接近三个值完全相同；或者 ALS/IR/PS 全是 0，换个房间也不变。

**原因。** 这颗片**不支持自动递增的突发读**。对同一个时刻取数：
逐寄存器读 `0x0A..0x0F` 得到 `00 00 08 00 07 00`，6 字节突发读却返回
`00 00 00 00 00 00`；另一种失败形态是把同一个 16 位字重复三次，于是三个通道看起来一样。

同一条总线上的 ICM-20608 用 14 字节突发读完全正常，所以这是 AP3216C 的特性，
不是软 I²C 的局限。

**处理。** 数据寄存器逐个读（`i2c_reg_read_byte`）。另外注意这颗片是**低字节在前**，
ICM-20608 是**高字节在前**，字节序别混。

## LED 不亮或常亮

**症状。** 固件在跑（`OSRunning` 为 1，`OSTime` 在涨），但 LED 没有预期变化。

**判断。** 读 `GPIOF->MODER`（`0x40021400`）与 `GPIOF->ODR`（`0x40021414`）。
PF11、PF12 的 MODER 应为 1（输出），`RCC->AHB1ENR`（`0x40023830`）的第 5 位应为 1。
MODER 为 0 说明 `dev_gpiof` 没初始化到，回头看 `board/devices.c` 里它的级别与优先级，
以及 `board/board.c` 的优先级表。
`ODR` 对应位为 0 表示该灯亮：低电平点亮，别按高电平点亮的习惯读。

**处理。** 共阳接法下 `LED_R(ON)` 写的是 `GPIO_PIN_RESET`。改接线或换板时同步改
`board/devices.c` 里该通道的 `active_low`，不要改驱动或调用处的极性。

## ST-LINK_gdbserver 报 `Target unknown MCU target`

**症状。** `ST-LINK_gdbserver` 启动即失败，报 `Target unknown MCU target`，
而同一块板子上 `STM32_Programmer_CLI` 工作正常。

**判断。** 本机的 ST-Link 固件为 `V2J45M30`，CubeCLT 7.14 版的 GDB Server 认不出这个组合，
CubeProgrammer 提示过固件可升级。属于工具版本问题，不是固件问题。

**处理。** 烧写与自检都用 `STM32_Programmer_CLI`，不依赖 GDB Server；
需要源码级调试时先升级 ST-Link 固件再试。
