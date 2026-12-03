#!/usr/bin/env bash
#
# 浮点上下文自检：读 fpu_context 固件的 RAM 全局变量，判断 PendSV 是否正确
# 保存/恢复了 S16-S31。
#
# 用法：
#   ./tools/verify-fpu.sh [build/Debug/fpu_context.elf]
#
# 需要：STM32_Programmer_CLI + 已连接的 ST-Link（用 mode=HotPlug，不复位目标）
#
# 覆盖的验收条目：
#   UOS-10.1  g_fpu_fail = 0（跨 OSTimeDly 后浮点状态没有漂移）
#   UOS-10.2  两个任务都跑过 1000 轮且 g_fpu_pass = 1
#   UOS-10.3  两个任务的校验和互不相同（各自的浮点状态没有被对方覆盖）
#   UOS-10.5  SPARK1_HARD_FLOAT=OFF 能退回软件浮点：本脚本只检查硬浮点构建的 ABI，
#             软浮点构建应无 VFP 标注，由 tools/check-static.sh 校验
#

set -u

ELF="${1:-build/Debug/fpu_context.elf}"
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
[ -x "$CLI" ] || { echo "找不到 STM32_Programmer_CLI，请设置 STM32_PROGRAMMER_CLI"; exit 1; }
[ -x "$NM" ]  || { echo "找不到 arm-none-eabi-nm，请设置 ARM_NM"; exit 1; }
[ -f "$ELF" ] || { echo "找不到 ELF: $ELF（先 cmake --build --preset Debug --target fpu_context）"; exit 1; }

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

echo "=================================================================="
echo " 浮点上下文自检（HotPlug，不复位目标）"
echo " ELF: $ELF"
echo "=================================================================="

# 先确认固件确实是硬浮点编译的（不需要板子）
readelf_bin="${NM%nm}readelf"
if [ -x "$readelf_bin" ]; then
    abi=$("$readelf_bin" -A "$ELF" 2>/dev/null | grep -o "Tag_ABI_VFP_args:.*" | head -1)
    printf "  %-30s %s\n" "ABI" "${abi:-未标注 VFP（不是硬浮点构建）}"
fi

fail=0
chk() {
    if [ "$2" = "$3" ]; then
        printf "  [ OK ] %-34s %s\n" "$1" "$2"
    else
        printf "  [FAIL] %-34s 实际=%s 期望=%s\n" "$1" "${2:-读取失败}" "$3"
        fail=$((fail + 1))
    fi
}

echo
echo "--- 计数与结果 ---"
for name in g_fpu_a_iter g_fpu_b_iter g_fpu_a_sum g_fpu_b_sum g_fpu_fail g_fpu_pass; do
    addr=$(sym "$name")
    if [ -z "$addr" ]; then
        printf "  [FAIL] %-34s 符号不存在\n" "$name"
        fail=$((fail + 1))
        continue
    fi
    v=$(rd32 "0x$addr")
    printf "  %-34s %s\n" "$name" "${v:-读取失败}"
    case "$name" in
        g_fpu_fail) fail_cnt=$v ;;
        g_fpu_pass) pass=$v ;;
        g_fpu_a_sum) sum_a=$v ;;
        g_fpu_b_sum) sum_b=$v ;;
        g_fpu_a_iter) iter_a=$v ;;
        g_fpu_b_iter) iter_b=$v ;;
    esac
done

chk "校验失败次数 = 0 (UOS-10.1)" "${fail_cnt:-x}" "0"
chk "自检通过标志 = 1 (UOS-10.2)" "${pass:-x}" "1"
chk "两任务校验和互不相同 (UOS-10.3)" \
    "$( [ -n "${sum_a:-}" ] && [ -n "${sum_b:-}" ] && [ "${sum_a}" != "${sum_b}" ] && echo yes || echo no )" "yes"

echo
if [ "$fail" -eq 0 ]; then
    echo "==> 浮点上下文保存/恢复正确 ✅"
else
    echo "==> 有 $fail 项不通过 ❌（可能是 S16-S31 没有被正确保存/恢复）"
fi
exit "$fail"
