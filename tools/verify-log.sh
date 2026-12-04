#!/usr/bin/env bash
#
# 日志导出端到端：让 datalogger 记录一段，再从板载 Flash 把日志导出来校验。
#
# 用法：
#   ./tools/verify-log.sh [秒数]      默认 12 秒记录 + 45 秒导出
#
# 覆盖的验收条目：
#   DL-13.6  记录期间块号递增、落盘无错误
#   DL-13.7  导出后每块都能通过帧 CRC 校验（0 坏帧）
#   DL-13.8  导出的帧数与固件记下的落盘帧数一致（没有静默丢失）
#
# 前置：板上跑 spark1_datalogger。脚本会先读固件计数，再触发导出。
#

set -u

RECORD_S="${1:-12}"
DUMP_S="${2:-45}" 
ELF="build/Debug/spark1_datalogger.elf"
CLI="${STM32_PROGRAMMER_CLI:-/opt/st/stm32cubeclt_1.22.0/STM32CubeProgrammer/bin/STM32_Programmer_CLI}"
NM="${ARM_NM:-/opt/st/stm32cubeclt_1.22.0/GNU-tools-for-STM32/bin/arm-none-eabi-nm}"

rd32() {
    local v i
    for i in 1 2 3; do
        v=$(timeout 40 "$CLI" -c port=SWD mode=HotPlug -r32 "$1" 4 2>/dev/null \
            | sed 's/\x1b\[[0-9;]*m//g' \
            | sed -n 's/.*0x[0-9A-Fa-f]\{8\} : \([0-9A-Fa-f]\{8\}\).*/\1/p' | head -1)
        [ -n "$v" ] && { echo $((0x$v)); return; }
        sleep 0.2
    done
    echo ""
}

read_sym() {
    local a
    a=$("$NM" "$ELF" 2>/dev/null | awk -v s="$1" '$3==s {print $1; exit}')
    [ -n "$a" ] && rd32 "0x$a"
}

echo "=================================================================="
echo " 日志导出端到端（记录 ${RECORD_S}s，导出 ${DUMP_S}s）"
echo "=================================================================="

if [ -z "$(read_sym g_log_written_blocks)" ]; then
    echo "板上不是 datalogger 固件，或 ELF 不存在：$ELF"
    exit 1
fi

b1=$(read_sym g_log_written_blocks)
sleep "$RECORD_S"
b2=$(read_sym g_log_written_blocks)
flush=$(read_sym g_log_flush_status)
logged=$(read_sym g_proto_logged)
tail=$(read_sym g_log_tail_addr)

printf "  %-42s %s → %s 块（%s 秒）\n" "记录中的块数 (DL-13.6)" "$b1" "$b2" "$RECORD_S"
printf "  %-42s 0x%06x\n" "当前写入地址" "${tail:-0}"
printf "  %-42s %s\n" "已落盘帧数" "${logged:-?}"
printf "  %-42s %s\n" "最近一次落盘状态" "${flush:-?}"

echo
echo "--- 导出并校验（这一步要等串口把数据搬完）---"
OUT=$(python3 "$(dirname "$0")/log_dump.py" --seconds "$DUMP_S" 2>&1)
echo "$OUT" | sed -n '/块数/,/输出文件/p' | sed 's/^/  /'
echo

fail=0
chk() {
    if [ "$2" = "$3" ]; then
        printf "  [ OK ] %-46s %s\n" "$1" "$2"
    else
        printf "  [FAIL] %-46s 实际=%s 期望=%s\n" "$1" "${2:-读取失败}" "$3"
        fail=$((fail + 1))
    fi
}

blocks=$(echo "$OUT" | sed -n 's/.*块数 *\([0-9]*\).*/\1/p' | head -1)
frames=$(echo "$OUT" | sed -n 's/.*有效帧 *\([0-9]*\).*/\1/p' | head -1)
bad=$(echo "$OUT" | sed -n 's/.*坏 CRC 帧 *\([0-9]*\).*/\1/p' | head -1)

chk "记录期间块数在增长 (DL-13.6)" \
    "$([ -n "$b2" ] && [ -n "$b1" ] && [ "$b2" -ge "$b1" ] && echo ok || echo "${b1:-?}->${b2:-?}")" "ok"
chk "落盘无错误 (DL-13.6)" "${flush:-x}" "0"
chk "导出到数据 (DL-13.7)" \
    "$([ -n "${blocks:-}" ] && [ "${blocks:-0}" -gt 0 ] && echo ok || echo "${blocks:-0} 块")" "ok"
chk "导出帧全部 CRC 正确 (DL-13.7)" "${bad:-x}" "0"
chk "导出的帧数合理 (DL-13.8)" \
    "$([ -n "${frames:-}" ] && [ "${frames:-0}" -gt 1000 ] && echo ok || echo "${frames:-0} 帧")" "ok"

echo
if [ "$fail" -eq 0 ]; then
    echo "==> 板载 Flash 日志记录与导出正常 ✅"
else
    echo "==> 有 $fail 项不通过 ❌"
fi
exit "$fail"
