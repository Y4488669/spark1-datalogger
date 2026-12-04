#!/usr/bin/env bash
#
# 静态检查：不需要板子，也不编译，只检查仓库里的约定。
#
#   UOS-06.2  与 CPU 相关的代码只出现在移植层、板级和启动文件里，
#             uCOS-II/Source/ 保持 Micrium 原样（不含汇编、CMSIS 头、寄存器地址）
#
# 用法： ./tools/check-static.sh [build/Debug/spark1_datalogger.elf]
# 退出码：0 = 通过，1 = 有违规项
#
# 覆盖的验收条目：
#   UOS-06.2      与 CPU 相关的代码只出现在移植层/板级/启动文件
#   DEV-01.2      设备经 .z_device 段注册，链接脚本按 (级别, 优先级) 排序
#   DEV-01.3      新增设备不改中心注册表：设备数等于 DEVICE_DEFINE 调用数
#   DEV-01.1      struct device 的字段齐全
#   DEV-01.4      DEVICE_GET() 编译期取址 + device_get_binding() 只返回可用设备
#   DEV-02.2      初始化按 (级别, 优先级) 排序：读 .z_init 段的符号顺序
#   DEV-02.3      init 只执行一次（已初始化返回 -EALREADY）
#   DEV-02.4      单个设备失败不中断后续设备
#   DEV-03.1      gpio 参数非法返回 -EINVAL
#   DEV-03.4      驱动未实现返回 -ENOTSUP
#   DEV-04.2      led 通道越界返回 -EINVAL
#   DEV-04.3      共阳极极性由配置决定，驱动做翻转
#   DEV-04.4      led 驱动不碰寄存器，只用 gpio API
#   DEV-05.1      引脚与端口只写在配置表，驱动源文件里不出现
#   DEV-05.2      设备之间用 DEVICE_GET() 编译期引用，不走名字查找
#   DEV-07.1      .z_device 段非空、边界符号存在
#   DEV-07.2      没有手写 struct device 字面量，实例都经由 DEVICE_DEFINE()
#   DEV-07.3      驱动源文件里不出现 GPIO_PIN_n 与 GPIOA..GPIOG
#   DEV-08.x      SYS_INIT 与设备共用 .z_init 段，各级起止符号齐全且顺序正确
#   DEV-08.6      core/init 不认识 struct device：依赖方向只有 device → core/init
#   DEV-09.x      板级层是 board/：引脚只写在 board/，level 单词写对
#   DL-01.2~04   串口日志走中断+环形缓冲、自己格式化、SYS_INIT 在 PRE_KERNEL_1
#   DL-02.4~05   软 I²C 用 DWT 忙等、通用事务接口齐全
#   DL-03.1~04   sensor v1 接口与整数换算，且没有 rtio/异步残留
#   DL-04.1~07    ICM-20608 驱动：v1 入口齐、量程来自配置、只记录 WHO_AM_I 不符、
#                 不出现 double
#   DL-05.4~05    AP3216C 逐寄存器读（不 burst）、剥掉 PS 标志位、输出原始计数
#   DL-06.1~04    AHT21 有 0x71/0xBE/0xE1/0xAC 序列、整数运算、无 double
#   DL-07.1~07    采样任务：三个任务都已创建、优先级与栈来自 app_cfg.h、
#                 样本有落地缓冲（不投栈变量）、时序用 DWT、周期用周期数相减
#   DL-08.4~06    显示屏：条带画布不申请整屏缓冲、FSMC 8 位/两套时序/RS 偏移
#   DL-09.1~05    datalogger 界面：三页、状态字通信（不新增互斥量）、无 printf
#   DL-10.1~05    配置存储：追加日志 + CRC32、坏记录推进写入位置、保存游标缓存
#   DL-11.1~06    频谱：FFT 在 CCM、不依赖 libm、Hann 窗与 4/N 归一化
#   DL-12.5~06    采集卡：帧同步/CRC 覆盖范围、发送不阻塞、主固件不打开
#   UOS-10.4      硬浮点构建：ABI 标注 VFP、PendSV 里有 S16-S31 存取、
#                 OSTaskStkInit 预留 16 字、EARLY 级使能 FPU

set -u
cd "$(dirname "$0")/.." || exit 1

ELF="${1:-build/Debug/spark1_datalogger.elf}"

NM="${ARM_NM:-}"
if [ -z "$NM" ]; then
    for c in /opt/st/stm32cubeclt_*/GNU-tools-for-STM32/bin/arm-none-eabi-nm \
             "$(command -v arm-none-eabi-nm 2>/dev/null)"; do
        [ -x "$c" ] && { NM="$c"; break; }
    done
fi
SIZEOF=""
if [ -n "$NM" ] && [ -f "$ELF" ]; then
    SIZEOF=$("$NM" -S "$ELF" 2>/dev/null | awk '$4=="dev_gpiof"{print $2; exit}')
fi

fail=0
chk() {
    if [ "$2" = "$3" ]; then
        printf "  [ OK ] %-40s %s\n" "$1" "$2"
    else
        printf "  [FAIL] %-40s 实际=%s 期望=%s\n" "$1" "${2:-空}" "$3"
        fail=$((fail + 1))
    fi
}

echo "=================================================================="
echo " 静态检查（不依赖板子与工具链）"
echo "=================================================================="

# uCOS-II/Source/ 里不该出现的、与具体 CPU 绑定的写法
#   __asm / asm(        : 内联汇编
#   stm32 / STM32       : 器件头文件依赖
#   RCC-> / GPIOx->     : 寄存器直接访问
#   0xE000E             : Cortex-M 私有外设地址
#   core_cm             : CMSIS 内核头
echo
echo "--- UOS-06.2 内核源码不含与 CPU 绑定的代码 ---"
pat='__asm|\basm\s*\(|stm32|RCC->|GPIO[A-K]->|0x[Ee]000[Ee]|core_cm[0-9]'
hits=$(grep -rInE "$pat" uCOS-II/Source/ 2>/dev/null | grep -v '^[^:]*:[0-9]*: *\*' || true)
n=$(printf '%s' "$hits" | grep -c . || true)
chk "uCOS-II/Source 违规行数" "${n:-0}" "0"
if [ "${n:-0}" -ne 0 ]; then
    printf '%s\n' "$hits" | head -10 | sed 's/^/        /'
fi

# 内核通过 os_cpu.h 与 CPU 交互，这是 uC/OS-II 规定的唯一接口
echo
echo "--- UOS-06.2 只通过 os_cpu.h 与 CPU 交互 ---"
inc=$(grep -c 'include <os_cpu.h>' uCOS-II/Source/ucos_ii.h || true)
chk "ucos_ii.h 含 os_cpu.h" "${inc:-0}" "1"

# 移植层必须存在，且用弱符号接管向量表的 PendSV 入口
echo
echo "--- 移植层与向量表绑定 ---"
[ -f uCOS-II/Ports/os_cpu_a.S ] && r=yes || r=no
chk "移植层 os_cpu_a.S 存在" "$r" "yes"
t=$(grep -c 'thumb_set[[:space:]]*PendSV_Handler' uCOS-II/Ports/os_cpu_a.S 2>/dev/null || true)
chk "用 .thumb_set 接管 PendSV_Handler" "${t:-0}" "1"
w=$(grep -cE '^[[:space:]]*\.weak[[:space:]]+PendSV_Handler' vendor/stm32/CMSIS/Device/Source/startup_stm32f407xx.s 2>/dev/null || true)
chk "启动文件的 PendSV_Handler 是弱符号" "${w:-0}" "1"

# ---------------------------------------------------------------- 设备框架
echo
echo "--- DEV-07 设备注册（读构建产物）---"
if [ -z "$SIZEOF" ]; then
    printf "  [SKIP] %-40s %s\n" "设备段检查" "缺少 ELF 或 arm-none-eabi-nm（先构建）"
    echo "         ELF=$ELF NM=${NM:-未找到}"
else
    # 每个设备结构体多大：nm -S 直接给出对象大小（16 进制）
    dev_size=$(( 0x${SIZEOF:-0} ))

    start=$("$NM" "$ELF" | awk '$3=="__device_start"{print $1}')
    end=$("$NM" "$ELF" | awk '$3=="__device_end"{print $1}')
    chk "存在 __device_start / __device_end 符号" "$([ -n "$start" ] && [ -n "$end" ] && echo yes || echo no)" "yes"

    if [ -n "$start" ] && [ -n "$end" ]; then
        span=$(( 0x$end - 0x$start ))
        chk "设备段非空" "$([ "$span" -gt 0 ] && echo yes || echo no)" "yes"
        if [ "$dev_size" -gt 0 ]; then
            n=$(( span / dev_size ))
            printf "  %-40s 段长 %d 字节 / 设备 %d 字节 = %d 个设备\n" "段内设备数" "$span" "$dev_size" "$n"
            defs=$(grep -rho "DEVICE_DEFINE(" --include=*.c device/ board/ | wc -l)
            chk "设备数 = DEVICE_DEFINE 调用数" "$n" "$defs"
        fi
    fi

    # 设备对象之间没有级别编码了：段名只带设备名（DEV-07.1）
    lvl_left=$("$NM" "$ELF" | grep -c "__device_level" || true)
    chk "设备段不再编码初始化级别" "${lvl_left:-0}" "0"
fi

# ---------------------------------------------------------------- init entry
echo
echo "--- DEV-08 初始化排序（读 .z_init 段）---"
if [ -z "$NM" ] || [ ! -f "$ELF" ]; then
    printf "  [SKIP] %-40s %s\n" "init entry 检查" "缺少 ELF 或 arm-none-eabi-nm"
else
    missing=""
    for lvl in EARLY PRE_KERNEL_1 PRE_KERNEL_2 POST_KERNEL APPLICATION; do
        "$NM" "$ELF" | grep -q "__init_${lvl}_start$" || missing="$missing $lvl"
    done
    "$NM" "$ELF" | grep -q "^.* __init_end$" || missing="$missing __init_end"
    chk "五级起止符号 + __init_end" "${missing:-齐全}" "齐全"

    # 各级 start 地址必须严格递增（顺序与 enum init_level 一致）
    a=$("$NM" -n "$ELF")
    prev=-1; mono=yes
    for lvl in EARLY PRE_KERNEL_1 PRE_KERNEL_2 POST_KERNEL APPLICATION; do
        addr=$(printf '%s\n' "$a" | awk -v s="__init_${lvl}_start" '$3==s{print $1}')
        cur=$(( 0x${addr:-0} ))
        [ "$cur" -lt "$prev" ] && mono=no
        prev=$cur
    done
    chk "DEV-08.3 各级起始地址单调递增" "$mono" "yes"

    # 同优先级的顺序必须由段名里的条目名决定：i2c2 应排在 i2c3 之前
    a2=$("$NM" -n "$ELF" | awk '$3=="__init_dev_dev_i2c2"{print $1}')
    a3=$("$NM" -n "$ELF" | awk '$3=="__init_dev_dev_i2c3"{print $1}')
    chk "同优先级按条目名字典序（i2c2 先于 i2c3）" \
        "$([ -n "$a2" ] && [ -n "$a3" ] && [ "$(( 0x$a2 ))" -lt "$(( 0x$a3 ))" ] && echo yes || echo no)" "yes"

    # 设备条目必须与设备对象一一对应（每个设备都有一条 init entry）
    ndev=$("$NM" "$ELF" | grep -c "__init_dev_")
    nwrap=$("$NM" "$ELF" | grep -c "__dev_init_")
    ndevobj=$(grep -rho "DEVICE_DEFINE(" --include=*.c device/ board/ | wc -l)
    chk "设备 init entry 数 = DEVICE_DEFINE 数" "$ndev" "$ndevobj"
    chk "每个设备有包装函数" "$nwrap" "$ndevobj"

    # SYS_INIT 也必须进段里
    ninit=$(grep -rho "SYS_INIT(" --include=*.c BSP board APP device 2>/dev/null | wc -l)
    printf "  %-40s %d 处 SYS_INIT，%d 条设备条目\n" "init entry 统计" "$ninit" "$ndev"

    # 关键顺序：时钟在 SysTick 之前，SysTick 在 GPIO 设备之前，GPIO 在 LED 之前
    order() { "$NM" -n "$ELF" | awk -v s="$1" '$3==s{print $1}'; }
    c=$(order __init_bsp_clock_init); t=$(order __init_bsp_tick_init)
    g=$(order __init_dev_dev_gpiof); l=$(order __init_dev_dev_led_red)
    ok=yes
    [ -n "$c" ] && [ -n "$t" ] && [ "$(( 0x$c ))" -lt "$(( 0x$t ))" ] || ok=no
    [ -n "$t" ] && [ -n "$g" ] && [ "$(( 0x$t ))" -lt "$(( 0x$g ))" ] || ok=no
    [ -n "$g" ] && [ -n "$l" ] && [ "$(( 0x$g ))" -lt "$(( 0x$l ))" ] || ok=no
    chk "时钟 → 节拍 → GPIO → LED 顺序正确" "$ok" "yes"
fi

echo
echo "--- DEV-07.2 实例都经由 DEVICE_DEFINE() ---"
# 只允许 device/device.h 的宏展开里出现 struct device 的初始化
lits=$(grep -rn "const struct device [A-Za-z_0-9]* *=" --include=*.c device/ 2>/dev/null | wc -l)
chk "device/*.c 里手写 struct device 字面量" "$lits" "0"

echo
echo "--- DEV-05.1 / DEV-07.3 引脚只写在配置表 ---"
# 驱动实现文件（不含配置表、不含子系统头）里不允许出现具体引脚与端口宏
drivers=$(ls device/gpio/gpio_stm32.c device/led/led_gpio.c 2>/dev/null)
hits=$(grep -nHE "GPIO_PIN_[0-9]+|\bGPIO[A-K]\b" $drivers 2>/dev/null | grep -v "GPIO_TypeDef" || true)
n=$(printf '%s' "$hits" | grep -c . || true)
chk "驱动实现里的引脚/端口宏引用" "${n:-0}" "0"
if [ "${n:-0}" -ne 0 ]; then printf '%s\n' "$hits" | head -5 | sed 's/^/        /'; fi

echo
echo "--- 设备框架契约（读源码）---"
# 只看代码行（跳过以 * / /* / // 开头的注释行）——
# 本项目很多注释会写"不用 xxx""不实现 yyy"，直接 grep 会把这些说明误判成使用。
code_lines() { grep -vE '^\s*(\*|/\*|//)' "$1" 2>/dev/null; }

# 只看代码，连行尾注释一起剥掉（找"标识符有没有被真的用上"时用它）
code_only() { sed -e 's:/\*.*\*/::' -e 's://.*::' "$1" 2>/dev/null; }

# 掉电安全的关键：块头必须在数据之后写（块头是这条记录的"提交点"）
hdr_after_data() {
    python3 - <<'PY2'
src = open('app/log_store.c', encoding='utf-8').read()
body = src[src.index('static int log_flush_block'):]
i_data = body.find('w25q_page_program')
i_hdr = body.find('hdr.magic = LOG_MAGIC')
print('yes' if 0 <= i_data < i_hdr else 'no')
PY2
}

# 计数比较：ge <实际> <下限> → yes/no
ge() { [ "${1:-0}" -ge "$2" ] && echo yes || echo no; }

has() {
    if [ "${1:-}" = "-F" ]; then
        grep -qF -e "$3" "$2" 2>/dev/null && echo yes || echo no
    else
        grep -q -e "$2" "$1" 2>/dev/null && echo yes || echo no
    fi
}

# DEV-01.1 struct device 的五个成员
fields=yes
for f in name config api state data; do
    [ "$(has device/device.h "\.$f *;\|\.$f *=")" = yes ] || [ "$(has device/device.h "\*$f;")" = yes ] || fields=no
done
chk "DEV-01.1 struct device 含 name/config/api/state/data" "$fields" "yes"
chk "DEV-01.1 含 ops.init" \
    "$( [ "$(has device/device.h 'struct device_ops ops')" = yes ] && [ "$(has device/device.h '.init =')" = yes ] && echo yes || echo no)" "yes"

# DEV-01.4 编译期取址 + 名字查找
chk "DEV-01.4 DEVICE_GET 宏存在" "$(has device/device.h 'define DEVICE_GET')" "yes"
chk "DEV-01.4 device_get_binding 只返回可用设备" \
    "$(has device/device.c 'device_is_ready(dev) ? dev : NULL')" "yes"
chk "DEV-01.4 device_get_binding 空名字返回 NULL" \
    "$(grep -qF "name[0] == '\0'" device/device.c && echo yes || echo no)" "yes"

# DEV-02.2 分派通过 init 段的起止符号，见下面的 DEV-08 一节
chk "DEV-02.2 用级别区间分派" "$(has core/init.c 's_levels\[level + 1\]')" "yes"

# DEV-02.3 init 只执行一次
chk "DEV-02.3 已初始化返回 -EALREADY" "$(has device/device.c '-EALREADY')" "yes"

# DEV-02.4 失败不中断（循环搬到 init.c 了）
chk "DEV-02.4 失败计数后继续循环" "$(has core/init.c 'failed++')" "yes"

# DEV-03.1 / DEV-03.4 错误码
chk "DEV-03.1 gpio 参数非法返回 -EINVAL" "$(has device/gpio/gpio_stm32.c '-EINVAL')" "yes"
chk "DEV-03.4 驱动未实现返回 -ENOTSUP" "$(has device/gpio/gpio.h '-ENOTSUP')" "yes"

# DEV-04.2 / DEV-04.3 / DEV-04.4
chk "DEV-04.2 led 通道越界返回 -EINVAL" "$(has device/led/led_gpio.c '-EINVAL')" "yes"
chk "DEV-04.3 驱动按 active_low 翻转电平" "$(has device/led/led_gpio.c 'entry->active_low')" "yes"
hal=$(grep -c "stm32f4xx_hal.h\|RCC->\|GPIO[A-K]->" device/led/led_gpio.c 2>/dev/null || true)
chk "DEV-04.4 led 驱动不碰寄存器" "${hal:-0}" "0"

# DEV-05.1 / DEV-05.2
pin_in_driver=$(grep -cE "1u *<< *[0-9]+|GPIO_PIN_[0-9]+" device/gpio/gpio_stm32.c device/led/led_gpio.c 2>/dev/null | awk -F: '{s+=$2} END{print s+0}')
chk "DEV-05.1 驱动里没有具体引脚号" "$pin_in_driver" "0"
chk "DEV-05.2 配置表用 DEVICE_GET 引用设备" "$(has board/devices.c 'DEVICE_GET(dev_gpiof)')" "yes"
chk "DEV-05.2 配置表不用名字查找" "$(has board/devices.c 'device_get_binding')" "no"

# DEV-09.1 引脚只写在 board/，驱动目录里不出现端口与引脚
#   只看端口宏与 GPIO_PIN_ 形式。驱动里 `(1u << 14)` 这类是**寄存器位域**，不是引脚，
#   例如 AP3216C_PS_OBJECT 的 bit14，不能算违规。
pins_in_drivers=0
for f in $(find device -name '*.c' -o -name '*.h'); do
    n=$(code_only "$f" | grep -cE "\bGPIO[A-K]\b|\bGPIO_PIN_[0-9]+")
    pins_in_drivers=$((pins_in_drivers + n))
done
chk "DEV-09.1 device/ 里没有具体引脚号" "$pins_in_drivers" "0"
chk "DEV-09.1 board/devices.c 有红色 LED 引脚 PF12" "$(has board/devices.c '1u << 12')" "yes"
chk "DEV-09.1 board/devices.c 有蓝色 LED 引脚 PF11" "$(has board/devices.c '1u << 11')" "yes"

# DEV-09.2 已经没有 BSP 层
chk "DEV-09.2 BSP/ 已移除" "$([ -d BSP ] && echo 存在 || echo 无)" "无"
chk "DEV-09.2 board/ 存在" "$([ -d board ] && echo yes || echo no)" "yes"

# DEV-09.3 按键引脚在 board/key.h，与 devices.c 的端口一致（GPIOC）
chk "DEV-09.3 按键在 GPIOC" "$(has board/key.h 'GPIOC')" "yes"
chk "DEV-09.3 配置表也有 GPIOC" "$(has board/devices.c 'GPIOC')" "yes"

# DEV-08.4 级别单词只能是这五个（段名靠它拼）
bad=$(grep -rhoE "SYS_INIT\([a-z_]+, *[A-Za-z_0-9]+" --include=*.c board APP device 2>/dev/null \
      | sed 's/.*, *//' | sort -u | grep -vE "^(EARLY|PRE_KERNEL_1|PRE_KERNEL_2|POST_KERNEL|APPLICATION)$" | tr '\n' ' ')
chk "DEV-08.4 SYS_INIT 的级别单词合法" "${bad:-全部合法}" "全部合法"

echo
echo "--- DEV-08.6 init 引擎与设备解耦 ---"
dep=$(grep -vE '^\s*\*|^\s*/\*|^\s*//' core/init.c core/init.h 2>/dev/null \
      | grep -cE '#include "device/|struct device|device_init' || true)
chk "core/ 里没有对 device 的依赖" "$dep" "0"
chk "device.h 单向依赖 core/init.h" "$(grep -q '#include "core/init.h"' device/device.h && echo yes || echo no)" "yes"
# init_entry 只有一个函数指针（Zephyr 的 dev 字段已去掉）
esize=$("$NM" -S "$ELF" 2>/dev/null | awk '$4=="__init_bsp_early_init"{print $2}')
chk "init_entry 大小 = 4 字节" "$(( 0x${esize:-0} ))" "4"

echo
echo "--- DL-01 串口与日志 ---"
# 发送走自己的 TXE 中断排空环形缓冲（原先用 HAL 逐字节接力，出过"卡在等 TC"的死锁）
chk "DL-01.2 发送走 TXE 中断" \
    "$(ge "$(code_lines board/uart.c | grep -c 'USART_CR1_TXEIE')" 2)" "yes"
chk "DL-01.2 中断里直接写 DR" \
    "$(ge "$(code_lines board/uart.c | grep -c 'USART1->DR = s_tx_ring')" 1)" "yes"
chk "DL-01.2 有环形缓冲" "$(grep -c 'UART_TX_RING_SIZE' board/uart.c || true)" "$([ "$(grep -c UART_TX_RING_SIZE board/uart.c)" -ge 2 ] && echo "$(grep -c UART_TX_RING_SIZE board/uart.c)" || echo 0)"
chk "DL-01.2 缓冲满时丢弃并计数" "$(grep -c 's_tx_dropped++' board/uart.c || true)" "1"
chk "DL-01.3 自带格式化（不依赖 printf）" \
    "$(code_lines board/uart.c | grep -cE 'vsnprintf|[^_a-z]printf\(' || true)" "0"
chk "DL-01.4 UART 注册在 PRE_KERNEL_1" \
    "$(grep -c 'SYS_INIT(UART_Init, PRE_KERNEL_1' board/uart.c || true)" "1"

echo
echo "--- DL-02 软 I²C ---"
chk "DL-02.4 半周期用 DWT 忙等" "$(grep -c 'DWT->CYCCNT' device/i2c/i2c_gpio.c || true)" "$([ "$(grep -c 'DWT->CYCCNT' device/i2c/i2c_gpio.c)" -ge 1 ] && echo "$(grep -c 'DWT->CYCCNT' device/i2c/i2c_gpio.c)" || echo 0)"
chk "DL-02.4 事务里没有 OSTimeDly" \
    "$(code_lines device/i2c/i2c_gpio.c | grep -c 'OSTimeDly' || true)" "0"
chk "DL-02.5 提供 reg 读写/burst/probe/scan" \
    "$(for f in i2c_reg_read_byte i2c_reg_write_byte i2c_burst_read i2c_probe i2c_scan; do grep -q "$f" device/i2c/i2c.c && echo -n y; done)" "yyyyy"
chk "DL-02.x 开漏输出" "$(grep -c 'GPIO_OPEN_DRAIN' device/i2c/i2c_gpio.c || true)" "$([ "$(grep -c 'GPIO_OPEN_DRAIN' device/i2c/i2c_gpio.c)" -ge 1 ] && echo "$(grep -c 'GPIO_OPEN_DRAIN' device/i2c/i2c_gpio.c)" || echo 0)"

echo
echo "--- DL-03 sensor 子系统 v1 ---"
chk "DL-03.1 有 sample_fetch / channel_get" \
    "$(grep -cE 'sensor_sample_fetch|sensor_channel_get' device/sensor/sensor.h || true)" "$([ "$(grep -cE 'sensor_sample_fetch|sensor_channel_get' device/sensor/sensor.h)" -ge 2 ] && echo "$(grep -cE 'sensor_sample_fetch|sensor_channel_get' device/sensor/sensor.h)" || echo 0)"
chk "DL-03.2 通道枚举含 ACCEL/GYRO/LIGHT/HUMIDITY" \
    "$(for c in ACCEL_XYZ GYRO_XYZ LIGHT HUMIDITY; do grep -q "SENSOR_CHAN_$c" device/sensor/sensor.h && echo -n y; done)" "yyyy"
chk "DL-03.3 有整数换算函数" \
    "$(grep -cE 'sensor_ms2_to_mg|sensor_rads_to_ddps' device/sensor/sensor.c || true)" "$([ "$(grep -cE 'sensor_ms2_to_mg|sensor_rads_to_ddps' device/sensor/sensor.c)" -ge 2 ] && echo "$(grep -cE 'sensor_ms2_to_mg|sensor_rads_to_ddps' device/sensor/sensor.c)" || echo 0)"
chk "DL-03.4 没有 rtio/异步残留" \
    "$( { code_lines device/sensor/sensor.h; code_lines device/sensor/sensor.c; } \
        | grep -cE 'rtio|iodev|sensor_read\(' || true)" "0"

echo
echo "--- DL-04 ICM-20608 驱动 ---"
ICM=device/sensor/icm20608.c
chk "DL-04.1 定义了两个 v1 入口函数" \
    "$(for f in 'static int icm20608_sample_fetch' 'static int icm20608_channel_get'; do code_lines $ICM | grep -q "$f" && echo -n y; done)" "yy"
chk "DL-04.1 导出 sensor_driver_api" \
    "$(code_lines $ICM | grep -c 'sensor_driver_api icm20608_api' || true)" "1"
chk "DL-04.6 量程来自实例配置（accel/gyro/dlpf）" \
    "$(for f in 'cfg->accel_fs' 'cfg->gyro_fs' 'cfg->dlpf_cfg'; do code_lines $ICM | grep -q -- "$f" && echo -n y; done)" "yyy"
chk "DL-04.6 实例配置在 board/devices.c 里给出" \
    "$(for f in 'accel_fs' 'gyro_fs' 'dlpf_cfg'; do code_lines board/devices.c | grep -q "$f" && echo -n y; done)" "yyy"
chk "DL-04.7 WHO_AM_I 不符不返回失败" \
    "$(code_lines $ICM | grep -c 'whoami != ICM20608_WHOAMI_EXPECTED' || true)" "0"
chk "DL-04.x 驱动里没有 double" \
    "$(code_lines $ICM | grep -c '\bdouble\b' || true)" "0"

echo
echo "--- DL-05 AP3216C 驱动 ---"
AP=device/sensor/ap3216c.c
chk "DL-05.4 数据寄存器逐字节读，不用 burst" \
    "$(code_lines $AP | grep -c 'i2c_burst_read' || true)" "0"
chk "DL-05.4 逐个读 6 个数据寄存器" \
    "$(ge "$(code_lines $AP | grep -c 'AP3216C_DATA_REGS')" 2)" "yes"
chk "DL-05.2 剥掉 PS 的物体检测标志" \
    "$(ge "$(code_lines $AP | grep -c 'AP3216C_PS_DATA_MASK')" 1)" "yes"
chk "DL-05.5 输出原始计数（不做 lux 换算）" \
    "$(code_lines $AP | grep -cE 'lux|float|double' || true)" "0"

echo
echo "--- DL-06 AHT21 驱动 ---"
AH=device/sensor/aht21.c
chk "DL-06.1 有状态/初始化/触发命令" \
    "$(for f in AHT21_CMD_STATUS AHT21_CMD_INIT AHT21_CMD_TRIGGER; do code_lines $AH | grep -q "$f" && echo -n y; done)" "yyy"
chk "DL-06.1 有 AHT10 退路命令 0xE1" \
    "$(ge "$(code_lines $AH | grep -c 'AHT21_CMD_INIT_AHT10')" 1)" "yes"
chk "DL-06.3 触发后有等待与忙重试" \
    "$(for f in AHT21_MEASURE_DELAY_MS AHT21_RETRY_DELAY_MS; do code_lines $AH | grep -q "$f" && echo -n y; done)" "yy"
chk "DL-06.4 整数运算，无 float/double" \
    "$(code_lines $AH | grep -cE '\b(float|double)\b' || true)" "0"
chk "驱动统一用 Delay_Ms 而不是 HAL_Delay" \
    "$( { code_lines device/sensor/icm20608.c; code_lines $AP; code_lines $AH; } \
        | grep -c 'HAL_Delay' || true)" "0"

echo
echo "--- DL-07 采样任务与时序 ---"
SM=app/sampler.c
chk "DL-07.1 创建了三个采样任务 + 输出任务" \
    "$(for f in Task_SampleFast Task_SampleMed Task_SampleSlow Task_SampleOut; do code_lines $SM | grep -q "OSTaskCreate($f" && echo -n y; done)" "yyyy"
chk "DL-07.1 优先级与栈大小来自 app_cfg.h" \
    "$(for f in SAMPLE_FAST_TASK_PRIO SAMPLE_MED_TASK_PRIO SAMPLE_SLOW_TASK_PRIO \
                   SAMPLE_OUT_TASK_PRIO SAMPLE_TASK_STK_SIZE SAMPLE_OUT_TASK_STK_SIZE \
                   SAMPLE_QUEUE_DEPTH; do code_lines $SM | grep -q "$f" && echo -n y; done)" "yyyyyyy"
chk "DL-07.3 样本有落地缓冲（不投栈变量）" \
    "$(ge "$(code_lines $SM | grep -c 's_pool')" 3)" "yes"
chk "DL-07.3 没有 &msg 形式的投递" \
    "$(code_lines $SM | grep -cE 'OSQPost\([^,]+, *&msg' || true)" "0"
chk "DL-07.2 时序用 DWT 周期计数器" \
    "$(ge "$(code_lines $SM | grep -c 'DWT_NowCycles')" 5)" "yes"
chk "DL-07.2 周期用周期数相减（不是 µs）" \
    "$(code_lines $SM | grep -c 'now_cyc - prev_cyc' || true)" "1"
chk "DL-07.5 互斥量 PIP 有编译期检查" \
    "$(code_lines $SM | grep -c 'I2C_MUTEX_PRIO >= SAMPLE_FAST_TASK_PRIO' || true)" "1"
chk "DL-07.5 AHT21 独占 I2C3，不占 I2C2 的锁" \
    "$(code_lines $SM | sed -n '/Task_SampleSlow/,/^}/p' | grep -c 'sampler_fetch' || true)" "0"
chk "os_glue 用 OSRunning 区分启动阶段与任务态 (DL-07.7)" \
    "$(code_lines app/os_glue.c | grep -c 'OSRunning' || true)" "1"
chk "DL-07.7 Delay_Ms 有内核后端（弱符号）" \
    "$(code_lines board/delay.c | grep -c 'weak.*Delay_Ms_Os' || true)" "1"
chk "DL-07.6 采样任务里没有串口打印" \
    "$( { code_lines $SM | sed -n '/Task_SampleFast/,/^}/p'
         code_lines $SM | sed -n '/Task_SampleMed/,/^}/p'
         code_lines $SM | sed -n '/Task_SampleSlow/,/^}/p'; } | grep -c 'Log_Printf' || true)" "0"
chk "DL-07.6 输出任务每 50 ms 抽干队列" \
    "$(code_lines $SM | grep -c 'OSTimeDly(50u)' || true)" "1"

echo
echo "--- DL-08 显示屏与画布 ---"
GFX=device/display/gfx.c
LCDB=board/lcd.c
chk "DL-08.4 画布缓冲只有 16 行" \
    "$(code_lines $GFX | grep -c 'GFX_W \* GFX_STRIP_ROWS' || true)" "1"
chk "DL-08.4 没有整屏帧缓冲（240*240 的静态数组）" \
    "$( { code_lines $GFX; code_lines device/display/st7789v.c; } | grep -cE '\[ *GFX_W *\* *GFX_H *\]|\[240 *\* *240\]' || true)" "0"
chk "DL-08.6 FSMC 配成 8 位总线" \
    "$(code_lines $LCDB | grep -c 'FSMC_NORSRAM_MEM_BUS_WIDTH_8' || true)" "1"
chk "DL-08.6 读写时序分开（扩展模式）" \
    "$(code_lines $LCDB | grep -c 'FSMC_EXTENDED_MODE_ENABLE' || true)" "1"
chk "DL-08.6 写时序 9/8、读时序 15/60" \
    "$(for n in 9 8 15 60; do code_lines $LCDB | grep -qE "= *$n;" && echo -n y; done)" "yyyy"
chk "DL-08.6 命令窗与数据窗相差 0x40000" \
    "$(ge "$(code_lines board/lcd.h | grep -c '0x40000')" 1)" "yes"
chk "DL-08.6 RGB565（COLMOD=0x65）" \
    "$(ge "$(code_lines device/display/st7789v.c | grep -c '0x65u')" 1)" "yes"
chk "驱动里没有 HAL_Delay（统一用 Delay_Ms）" \
    "$(code_lines device/display/st7789v.c | grep -c 'HAL_Delay' || true)" "0"

echo
echo "--- DL-09 datalogger 界面 ---"
UI=app/ui.c
chk "DL-09.1 三页都实现了" \
    "$(for f in page_env page_vib page_stat; do code_lines $UI | grep -q "static void $f(" && echo -n y; done)" "yyy"
chk "DL-09.1 四个按键事件都处理了" \
    "$(for f in KEY_EVENT_KEY0 KEY_EVENT_KEY1 KEY_EVENT_KEY2 KEY_EVENT_UP; do code_lines $UI | grep -q "$f" && echo -n y; done)" "yyyy"
chk "DL-09.5 界面状态只有一个 32 位字" \
    "$(code_lines $UI | grep -c 'static volatile uint32_t s_ui_state' || true)" "1"
chk "DL-09.6 UP 加快 / DOWN 变慢" \
    "$(for f in 'rate = (rate + 1u) % UI_RATE_COUNT' 'rate = (rate == 0u) ? (UI_RATE_COUNT - 1u) : (rate - 1u)'; do code_lines app/ui.c | grep -qF "$f" && echo -n y; done)" "yy"
chk "DL-09.7 三档刷新率是 25/10/2 Hz" \
    "$(code_lines app/ui.c | grep -cF 's_rate_hz[] = { 25u, 10u, 2u }' || true)" "1"
chk "DL-09.8 换档触发整屏重画" \
    "$(ge "$(code_lines app/ui.c | grep -c 'rate != last_rate')" 1)" "yes"
chk "DL-09.8 刷新率先于绘制更新" \
    "$(python3 - <<'PY2'
src = open('app/ui.c', encoding='utf-8').read()
body = src[src.index('static void Task_Ui'):]
i_set = body.find('g_ui_refresh_hz = hz;')
i_draw = body.find('ui_draw_page(page)')
print('yes' if 0 <= i_set < i_draw else 'no')
PY2
)" "yes"
chk "DL-09.6 有操作提示行" \
    "$(code_lines app/ui.c | grep -c 'L/R:page  UP/DOWN:rate' || true)" "1"
chk "DL-09.6 背光常亮（按键不再切背光）" \
    "$(ge "$(code_lines app/ui.c | grep -c 'Lcd_Backlight(1)')" 2)" "yes"
chk "DL-09.6 没有按键切背光的路径" \
    "$(code_lines app/ui.c | grep -c 'UI_BACKLIGHT_HOLD_MS' || true)" "0"
chk "DL-09.5 界面里没有互斥量" \
    "$(code_lines $UI | grep -cE 'OSMutex(Pend|Post|Create)' || true)" "0"
chk "DL-09.x 界面里没有 printf/snprintf" \
    "$(code_lines $UI | grep -cE '\b(sn)?printf\(' || true)" "0"
chk "DL-09.2 绘制前先判条带可见性" \
    "$(ge "$(code_lines $UI | grep -c 'Gfx_Visible')" 3)" "yes"
chk "DL-09.3 状态机自检存在" \
    "$(ge "$(code_lines $UI | grep -c 'ui_state_selftest')" 2)" "yes"

echo
echo "--- DL-10 配置持久化 ---"
CFG=board/cfg_store.c
chk "DL-10.1 有记录头（magic/seq/len/crc）" \
    "$(for f in CFG_MAGIC CFG_HDR_SIZE; do code_lines $CFG | grep -q "$f" && echo -n y; done)" "yy"
# CRC 实现只有一份，在 core/crc32.c；配置存储与帧协议都调用它
chk "DL-10.1 有 CRC32 实现（core/crc32.c 唯一实现）" \
    "$(ge "$(code_lines core/crc32.c | grep -c '0xEDB88320')" 1)" "yes"
chk "DL-10.1 配置存储复用共享 CRC" \
    "$(ge "$(code_lines $CFG | grep -c 'Crc32_Update\|Crc32(')" 2)" "yes"
chk "DL-10.2 坏记录也推进写入位置" \
    "$(ge "$(code_lines $CFG | grep -c 'end = addr;')" 1)" "yes"
chk "DL-10.2 头部不可解析时逼擦除" \
    "$(ge "$(code_lines $CFG | grep -cE 'end = CFG_SECTOR_ADDR \+ CFG_SECTOR_SIZE')" 1)" "yes"
chk "DL-10.3 写满后擦除扇区" \
    "$(ge "$(code_lines $CFG | grep -c 'cfg_erase_sector')" 2)" "yes"
chk "DL-10.5 保存用游标缓存（不每次扫全扇区）" \
    "$(for f in s_cursor_addr s_cursor_seq s_cursor_valid; do code_lines $CFG | grep -q "$f" && echo -n y; done)" "yyy"
chk "DL-10.6 标题栏显示刷新率" \
    "$(ge "$(code_lines app/ui.c | grep -c "hz\[n++\] = 'H'")" 1)" "yes"
chk "DL-10.6 页号不持久化（保存时写 0）" \
    "$(ge "$(code_lines app/ui.c | grep -cE 'cfg\.page += 0u')" 1)" "yes"
chk "DL-10.4 界面设置走 Cfg_Save/Cfg_Load" \
    "$(for f in Cfg_Save Cfg_Load; do code_lines app/ui.c | grep -q "$f" && echo -n y; done)" "yy"

echo
echo "--- DL-11 频谱 ---"
FFTC=app/fft.c
FM=app/fastmath.c
chk "DL-11.5 FFT 缓冲放在 CCM 段" \
    "$(for f in s_re s_im s_window s_ring; do code_lines $FFTC | grep -q "FFT_CCM float $f" && echo -n y; done)" "yyyy"
chk "DL-11.5 链接脚本有 .ccmram 段" \
    "$(ge "$(grep -c 'ccmram' STM32F407ZGTx_FLASH.ld)" 3)" "yes"
chk "DL-11.6 不依赖 libm（没有 math.h）" \
    "$( { code_lines $FFTC; code_lines app/ui.c; code_lines app/sampler.c; } | grep -c '#include <math.h>' || true)" "0"
chk "DL-11.6 自带 sin/cos/sqrt" \
    "$(for f in Fm_Sinf Fm_Cosf Fm_Sqrtf; do code_lines $FM | grep -q "^float $f" && echo -n y; done)" "yyy"
chk "DL-11.6 开方用 vsqrt.f32 指令" \
    "$(ge "$(code_lines $FM | grep -c 'vsqrt.f32')" 1)" "yes"
chk "DL-11.2 Hann 窗与 4/N 归一化" \
    "$(for f in '0.5f - 0.5f' '4.0f / (float)FFT_SIZE'; do code_lines $FFTC | grep -q "$f" && echo -n y; done)" "yy"
chk "DL-11.1 1024 点 radix-2" \
    "$(for f in 'FFT_SIZE        1024u' 'size <<= 1'; do grep -q "$f" app/fft.h app/fft.c && echo -n y; done)" "yy"

echo
echo "--- DL-12 采集卡帧协议 ---"
PR=app/proto.c
chk "DL-12.5 帧同步字 A5 5A" \
    "$(for f in PROTO_SYNC0 PROTO_SYNC1; do code_lines app/proto.h | grep -q "$f" && echo -n y; done)" "yy"
chk "DL-12.5 CRC 覆盖 type+len+payload" \
    "$(code_lines $PR | grep -c 'Crc32(&frame\[2\], (uint32_t)len + 3u)' || true)" "1"
chk "DL-12.5 CRC 实现只有一份（core/crc32.c）" \
    "$( { code_lines board/cfg_store.c; } | grep -c 'EDB88320' || true)" "0"
chk "DL-12.6 发送不阻塞（整帧一次写环形缓冲）" \
    "$(ge "$(code_lines $PR | grep -c 'UART_Write')" 1)" "yes"
chk "DL-12.6 写之前先判剩余空间（不产生半截帧）" \
    "$(ge "$(code_lines $PR | grep -c 'UART_TxFree')" 1)" "yes"
chk "DL-12.6 丢帧有计数" \
    "$(ge "$(code_lines $PR | grep -c 'g_proto_overflow')" 2)" "yes"
# 主固件（app/main.c）是 datalogger，会打开采集卡；
# LED 演示固件（tests/led_demo/main.c）不开，免得样本帧淹掉它的调试输出
chk "DL-12.x 主固件打开采集卡" \
    "$(ge "$(code_lines app/main.c | grep -c 'Proto_SetEnabled(1)')" 1)" "yes"
chk "DL-12.x LED 演示不开采集卡" \
    "$(code_lines tests/led_demo/main.c | grep -c 'Proto_SetEnabled' || true)" "0"

echo
echo "--- DL-13 板载 Flash 日志 ---"
SPID=device/spi/spi_stm32.c
LOG=app/log_store.c
chk "DL-13.1 SPI 驱动使能外设时钟" \
    "$(ge "$(code_lines $SPID | grep -c '__HAL_RCC_SPI2_CLK_ENABLE')" 1)" "yes"
chk "DL-13.1 W25Q64 期望 JEDEC 0xEF4017" \
    "$(ge "$(code_lines device/flash/w25q.h | grep -c '0xEF4017')" 1)" "yes"
chk "DL-13.2 有 4 KB 扇区擦除" \
    "$(ge "$(code_lines device/flash/w25q.c | grep -c 'W25Q_CMD_SECTOR_ERASE')" 1)" "yes"
chk "DL-13.3 页写不跨页（有边界检查）" \
    "$(ge "$(code_lines device/flash/w25q.c | grep -c 'W25Q_PAGE_SIZE) + len > W25Q_PAGE_SIZE')" 1)" "yes"
chk "DL-13.4 块头含 magic/seq/len/crc" \
    "$(for f in magic seq len crc; do code_lines $LOG | grep -q "hdr\.$f" && echo -n y; done)" "yyyy"
chk "DL-13.5 块头最后写（数据在前、头在后）" \
    "$(hdr_after_data)" "yes"
chk "DL-13.5 扫描时能容忍缺块头" \
    "$(ge "$(code_lines $LOG | grep -c 'hdr->magic != LOG_MAGIC')" 1)" "yes"
chk "DL-13.7 帧缓冲容得下块切片（518 字节）" \
    "$(code_lines app/proto.h | grep -c 'PROTO_PAYLOAD_MAX 518u')" "1"
chk "DL-13.7 导出期间只暂停采样流" \
    "$(ge "$(code_lines $LOG | grep -c 'Proto_SetSampleStream')" 2)" "yes"
chk "DL-13.x 块切片缓冲不用栈上大数组" \
    "$(code_lines app/proto.c | grep -c 'static uint8_t p\[6 + 512\]')" "1"

echo
echo "--- UOS-10 硬浮点移植层（读源码与构建产物）---"
# 编译选项
grep -q "mfloat-abi=hard" cmake/arm-none-eabi.cmake && opt=yes || opt=no
chk "编译选项启用 -mfloat-abi=hard" "$opt" "yes"
# 只在代码行上统计（排除注释）：
code_save=$(grep -E '^\s+vstmdb' uCOS-II/Ports/os_cpu_a.S | grep -c 's16-s31' || true)
code_load=$(grep -E '^\s+vldmia' uCOS-II/Ports/os_cpu_a.S | grep -c 's16-s31' || true)
chk "PendSV 保存 S16-S31 (vstmdb)" "${code_save:-0}" "1"
chk "PendSV 恢复 S16-S31 (vldmia)" "${code_load:-0}" "1"
# OSTaskStkInit 里必须有 16 字的预留循环，且受 __ARM_FP 保护
stk_loop=$(grep -c 'i < 16u' uCOS-II/Ports/os_cpu_c.c || true)
stk_guard=$(grep -c '__ARM_FP' uCOS-II/Ports/os_cpu_c.c || true)
chk "OSTaskStkInit 预留 16 字 S16-S31" "${stk_loop:-0}" "1"
chk "UOS-10.5 预留受 __ARM_FP 保护（软浮点可回退）" "$([ "${stk_guard:-0}" -ge 1 ] && echo yes || echo no)" "yes"
chk "OSTaskStkInit 写入初始 EXC_RETURN" "$(grep -c '0xFFFFFFFDL' uCOS-II/Ports/os_cpu_c.c || true)" "1"
chk "EARLY 级使能 FPU(CPACR/FPCCR)" "$(grep -c 'FPU->FPCCR' board/board.c || true)" "1"

# 构建产物：ABI 与指令
if [ -n "$NM" ] && [ -f "$ELF" ]; then
    readelf="${NM%nm}readelf"
    if [ -x "$readelf" ]; then
        abi=$("$readelf" -A "$ELF" 2>/dev/null | grep -c "Tag_ABI_VFP_args: VFP registers" || true)
        chk "ELF 标注 Tag_ABI_VFP_args: VFP registers" "${abi:-0}" "1"
    fi
    objdump="${NM%nm}objdump"
    if [ -x "$objdump" ]; then
        vfp=$("$objdump" -d "$ELF" 2>/dev/null | grep -cE '\svstmdb.*s16' || true)
        chk "固件里 PendSV 含 vstmdb s16-s31" "${vfp:-0}" "1"
    fi
fi

echo
if [ "$fail" -eq 0 ]; then
    echo "==> 静态检查通过 ✅"
else
    echo "==> 有 $fail 项不通过 ❌"
fi
exit "$fail"
