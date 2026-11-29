#!/usr/bin/env bash
#
# 静态检查：不需要板子，也不编译，只检查仓库里的约定。
#
#   UOS-06.2  与 CPU 相关的代码只出现在移植层、板级和启动文件里，
#             uCOS-II/Source/ 保持 Micrium 原样（不含汇编、CMSIS 头、寄存器地址）
#
# 用法： ./tools/check-static.sh
# 退出码：0 = 通过，1 = 有违规项

set -u
cd "$(dirname "$0")/.." || exit 1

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

echo
if [ "$fail" -eq 0 ]; then
    echo "==> 静态检查通过 ✅"
else
    echo "==> 有 $fail 项不通过 ❌"
fi
exit "$fail"
