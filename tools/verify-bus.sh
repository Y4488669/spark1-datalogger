#!/usr/bin/env bash
#
# 总线自检：读 bus_scan 固件写在 RAM 里的扫描结果（不依赖串口）。
#
# 用法：
#   ./tools/verify-bus.sh [build/Debug/bus_scan.elf]
#
# 覆盖的验收条目：
#   DL-01.1  串口能打印（本脚本读不到串口，但 bus_scan 的打印内容即其输出；
#            串口本身由人工确认，见需求里的验收核对）
#   DL-02.1  I2C2（PF1/PF0）上扫描到 0x1E 与 0x68
#   DL-02.2  I2C3（PE0/PE1）上扫描到 0x38
#   DL-02.3  两条总线在设备框架里都已就绪（device_is_ready）
#

set -u

ELF="${1:-build/Debug/bus_scan.elf}"
CLI="${STM32_PROGRAMMER_CLI:-}"
NM="${ARM_NM:-}"

if [ -z "$CLI" ]; then
    for c in /opt/st/stm32cubeclt_*/STM32CubeProgrammer/bin/STM32_Programmer_CLI \
             "$(command -v STM32_Programmer_CLI 2>/dev/null)"; do
        [ -x "$c" ] && { CLI="$c"; break; }
    done
fi
if [ -z "$NM" ]; then
    for c in /opt/st/stm32cubeclt_*/GNU-tools-for-STM32/bin/arm-none-eabi-nm \
             "$(command -v arm-none-eabi-nm 2>/dev/null)"; do
        [ -x "$c" ] && { NM="$c"; break; }
    done
fi
[ -x "$CLI" ] || { echo "找不到 STM32_Programmer_CLI"; exit 1; }
[ -x "$NM" ]  || { echo "找不到 arm-none-eabi-nm"; exit 1; }
[ -f "$ELF" ] || { echo "找不到 ELF: $ELF（先构建 bus_scan 目标并烧写）"; exit 1; }

rd32() {
    local v i
    for i in 1 2 3; do
        v=$(timeout 40 "$CLI" -c port=SWD mode=HotPlug -r32 "$1" 4 2>/dev/null \
            | sed -n 's/.*0x[0-9A-Fa-f]\{8\} : \([0-9A-Fa-f]\{8\}\).*/\1/p')
        [ -n "$v" ] && { echo $((0x$v)); return; }
        sleep 0.2
    done
    echo ""
}

sym() { "$NM" "$ELF" 2>/dev/null | awk -v s="$1" '$3==s {print $1; exit}'; }

addr_of() {
    local a
    a=$(sym "$1")
    [ -n "$a" ] || { echo ""; return; }
    echo "0x$a"
}

echo "=================================================================="
echo " 总线自检（HotPlug，不复位目标）"
echo " ELF: $ELF"
echo "=================================================================="

fail=0
chk() {
    if [ "$2" = "$3" ]; then
        printf "  [ OK ] %-32s %s\n" "$1" "$2"
    else
        printf "  [FAIL] %-32s 实际=%s 期望=%s\n" "$1" "${2:-读取失败}" "$3"
        fail=$((fail + 1))
    fi
}

if [ -z "$(sym g_bus_scan_done)" ]; then
    echo "这个 ELF 里没有 bus_scan 的结果变量，请传 bus_scan.elf"
    exit 1
fi

done_flag=$(rd32 "$(addr_of g_bus_scan_done)")
chk "扫描已执行完 (DL-02.1)" "${done_flag:-x}" "1"

# 两条总线上的设备列表
read_list() {   # $1=符号名  $2=最多读几个
    local base i v
    base=$(addr_of "$1")
    for i in $(seq 0 $(($2 - 1))); do
        v=$(rd32 "$(printf '0x%x' $(( base + i * 4 )))")
        [ -n "$v" ] && [ "$v" != "0" ] && printf "0x%02x " "$v"
    done
}

list2=$(read_list g_i2c2_addrs 8)
list3=$(read_list g_i2c3_addrs 8)
printf "  %-32s %s\n" "I2C2 (PF1/PF0)" "${list2:-（空）}"
printf "  %-32s %s\n" "I2C3 (PE0/PE1)" "${list3:-（空）}"

has() { case " $1 " in *" $2 "*) echo yes ;; *) echo no ;; esac; }

chk "I2C2 找到 AP3216C 0x1e (DL-02.1)" "$(has "$list2" 0x1e)" "yes"
chk "I2C2 找到 ICM-20608 0x68 (DL-02.1)" "$(has "$list2" 0x68)" "yes"
chk "I2C3 找到 AHT21 0x38 (DL-02.2)" "$(has "$list3" 0x38)" "yes"

ok_flag=$(rd32 "$(addr_of g_bus_scan_ok)")
chk "设备全部就绪且三传感器齐 (DL-02.3)" "${ok_flag:-x}" "1"

echo
if [ "$fail" -eq 0 ]; then
    echo "==> 软 I²C 与设备框架正常 ✅"
else
    echo "==> 有 $fail 项不通过 ❌"
fi
exit "$fail"
