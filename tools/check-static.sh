#!/usr/bin/env bash
#
# 静态检查：不需要板子，也不编译，只检查仓库里的约定。
#
#   UOS-06.2  与 CPU 相关的代码只出现在移植层、板级和启动文件里，
#             uCOS-II/Source/ 保持 Micrium 原样（不含汇编、CMSIS 头、寄存器地址）
#
# 用法： ./tools/check-static.sh [build/Debug/spark1_ucos_ii_led.elf]
# 退出码：0 = 通过，1 = 有违规项
#
# 覆盖的验收条目：
#   UOS-06.2      与 CPU 相关的代码只出现在移植层/板级/启动文件
#   DEV-01.2      设备经 .z_device 段注册，链接脚本按 (级别, 优先级) 排序
#   DEV-01.3      新增设备不改中心注册表：设备数等于 DEVICE_DEFINE 调用数
#   DEV-01.1      struct device 的字段齐全
#   DEV-01.4      DEVICE_GET() 编译期取址 + device_get_binding() 名字查找
#   DEV-02.2      三级初始化函数区分级别（device.c 的级别区间）
#   DEV-02.3      init 只执行一次
#   DEV-02.4      单个设备失败不中断后续设备
#   DEV-03.1      gpio 参数非法返回 -EINVAL
#   DEV-03.4      驱动未实现返回 -ENOTSUP
#   DEV-04.2      led 通道越界返回 -EINVAL
#   DEV-04.3      共阳极极性由配置决定，驱动做翻转
#   DEV-04.4      led 驱动不碰寄存器，只用 gpio API
#   DEV-05.1      引脚与端口只写在配置表，驱动源文件里不出现
#   DEV-05.2      设备之间用 DEVICE_GET() 编译期引用，不走名字查找
#   DEV-06.2      BSP/led.h 与 device/board/devices.c 的引脚号一致
#   DEV-07.1      .z_device 段非空、边界符号存在、设备按级别与优先级排列
#   DEV-07.2      没有手写 struct device 字面量，实例都经由 DEVICE_DEFINE()
#   DEV-07.3      驱动源文件里不出现 GPIO_PIN_n 与 GPIOA..GPIOG

set -u
cd "$(dirname "$0")/.." || exit 1

ELF="${1:-build/Debug/spark1_ucos_ii_led.elf}"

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
w=$(grep -cE '^[[:space:]]*\.weak[[:space:]]+PendSV_Handler' Drivers/CMSIS/Device/Source/startup_stm32f407xx.s 2>/dev/null || true)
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
            defs=$(grep -rho "DEVICE_DEFINE(" --include=*.c device/ | wc -l)
            chk "设备数 = DEVICE_DEFINE 调用数" "$n" "$defs"
        fi
    fi

    # 三个级别的边界符号都在（DEV-07.1）
    missing=""
    for lvl in 1 2 3; do
        for edge in start end; do
            "$NM" "$ELF" | grep -q "__device_level${lvl}_${edge}$" || missing="$missing level${lvl}_${edge}"
        done
    done
    chk "三级的起止符号齐全" "${missing:-齐全}" "齐全"

    # 设备顺序：级别 1 的最后一个设备不能晚于级别 2 的第一个（级别 2/3 为空时天然成立）
    order_ok=yes
    l1_end=$("$NM" "$ELF" | awk '$3=="__device_level1_end"{print $1}')
    l2_start=$("$NM" "$ELF" | awk '$3=="__device_level2_start"{print $1}')
    [ -n "$l1_end" ] && [ -n "$l2_start" ] && [ "$l1_end" = "$l2_start" ] || order_ok=no
    chk "级别区间首尾相接（排序生效）" "$order_ok" "yes"

    # 级别 1 内优先级：dev_gpio* 必须排在 dev_led_* 之前（prio 0 早于 20）
    a=$("$NM" -n "$ELF" | awk '$3=="dev_gpiof"{print $1}')
    b=$("$NM" -n "$ELF" | awk '$3=="dev_led_red"{print $1}')
    chk "优先级 0 的端口先于优先级 20 的 led" \
        "$([ -n "$a" ] && [ -n "$b" ] && [ "$(( 0x$a ))" -lt "$(( 0x$b ))" ] && echo yes || echo no)" "yes"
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
has() { grep -q -e "$2" "$1" 2>/dev/null && echo yes || echo no; }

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
chk "DEV-01.4 device_get_binding 实现存在" "$(has device/device.c 'device_get_binding')" "yes"

# DEV-02.2 三个级别的区间分支
lvl=yes
for n in 1 2 3; do
    [ "$(has device/device.c "__device_level${n}_start")" = yes ] || lvl=no
done
chk "DEV-02.2 三级初始化按区间分派" "$lvl" "yes"

# DEV-02.3 init 只执行一次
chk "DEV-02.3 已初始化则直接返回" "$(has device/device.c 'state->initialized) {')" "yes"

# DEV-02.4 失败不中断
chk "DEV-02.4 失败计数后继续循环" "$(has device/device.c 'failed++')" "yes"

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
chk "DEV-05.2 配置表用 DEVICE_GET 引用设备" "$(has device/board/devices.c 'DEVICE_GET(dev_gpiof)')" "yes"
chk "DEV-05.2 配置表不用名字查找" "$(has device/board/devices.c 'device_get_binding')" "no"

# DEV-06.2 BSP 与配置表的引脚号一致（红 12，蓝 11）
bsp_red=$(grep -c "GPIO_PIN_12" BSP/led.h 2>/dev/null || true)
bsp_blue=$(grep -c "GPIO_PIN_11" BSP/led.h 2>/dev/null || true)
dev_red=$(grep -c "1u << 12" device/board/devices.c 2>/dev/null || true)
dev_blue=$(grep -c "1u << 11" device/board/devices.c 2>/dev/null || true)
chk "DEV-06.2 红色 LED 引脚一致 (PF12)" "$([ "${bsp_red:-0}" -ge 1 ] && [ "${dev_red:-0}" -ge 1 ] && echo yes || echo no)" "yes"
chk "DEV-06.2 蓝色 LED 引脚一致 (PF11)" "$([ "${bsp_blue:-0}" -ge 1 ] && [ "${dev_blue:-0}" -ge 1 ] && echo yes || echo no)" "yes"

echo
if [ "$fail" -eq 0 ]; then
    echo "==> 静态检查通过 ✅"
else
    echo "==> 有 $fail 项不通过 ❌"
fi
exit "$fail"
