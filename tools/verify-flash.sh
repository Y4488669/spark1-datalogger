#!/usr/bin/env bash
#
# W25Q64 与日志层自检：读 flash_test 固件写在 RAM 里的结果。
#
# 用法：
#   ./tools/verify-flash.sh [build/Debug/flash_test.elf]
#
# 覆盖的验收条目：
#   DL-13.1  JEDEC ID = 0xEF4017（板载 W25Q64，8 MB）
#   DL-13.2  4 KB 扇区擦除后全 0xFF
#   DL-13.3  页写后读回逐字节一致
#   DL-13.4  日志层追加后能原样读回（块内 CRC 通过）
#   DL-13.5  撕裂块（有数据无块头，模拟写数据时断电）被跳过，续写位置正确
#
# ⚠️ 会擦除最后 8 个扇区（测试区），不影响前面的日志数据。
#

set -u

ELF="${1:-build/Debug/flash_test.elf}"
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
[ -f "$ELF" ] || { echo "找不到 ELF: $ELF"; exit 1; }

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
echo " W25Q64 与日志层自检（HotPlug，不复位目标）"
echo " ELF: $ELF"
echo "=================================================================="

if [ -z "$(read_sym g_f_ready)" ]; then
    echo "这个 ELF 里没有 flash_test 的结果变量，请传 flash_test.elf"
    exit 1
fi

fail=0
chk() {
    if [ "$2" = "$3" ]; then
        printf "  [ OK ] %-46s %s\n" "$1" "$2"
    else
        printf "  [FAIL] %-46s 实际=%s 期望=%s\n" "$1" "${2:-读取失败}" "$3"
        fail=$((fail + 1))
    fi
}

done_flag=$(read_sym g_f_done)
ready=$(read_sym g_f_ready)
jedec=$(read_sym g_f_jedec)
erase_ok=$(read_sym g_f_erase_ok)
write_ok=$(read_sym g_f_write_ok)
mismatch=$(read_sym g_f_mismatch)
erase_ms=$(read_sym g_f_erase_ms)
write_us=$(read_sym g_f_write_us)
l_init=$(read_sym g_l_init_ok)
l_append=$(read_sym g_l_append_ok)
l_blocks=$(read_sym g_l_blocks)
l_torn=$(read_sym g_l_torn_ok)
l_resume=$(read_sym g_l_resume_ok)

printf "  %-46s %s\n" "自检跑完" "${done_flag:-?}"
printf "  %-46s 0x%06x\n" "JEDEC ID" "${jedec:-0}"
printf "  %-46s %s ms\n" "4 KB 扇区擦除耗时" "${erase_ms:-?}"
printf "  %-46s %s µs\n" "页写 256 B 耗时" "${write_us:-?}"
printf "  %-46s %s 块\n" "日志层写下的块数" "${l_blocks:-?}"

chk "自检跑完" "${done_flag:-x}" "1"
chk "设备就绪" "${ready:-x}" "1"
chk "JEDEC ID = 0xEF4017（W25Q64）(DL-13.1)" "$(printf '%06x' "${jedec:-0}")" "ef4017"
chk "擦除后全 0xFF (DL-13.2)" "${erase_ok:-x}" "1"
chk "页写读回一致 (DL-13.3)" "${write_ok:-x}" "1"
printf "  %-46s %s\n" "不一致字节数" "${mismatch:-?}"
chk "日志层初始化 (DL-13.4)" "${l_init:-x}" "1"
chk "日志追加读回一致 (DL-13.4)" "${l_append:-x}" "1"
chk "写下了 2 个块 (DL-13.4)" "${l_blocks:-x}" "2"
chk "撕裂块被跳过 (DL-13.5)" "${l_torn:-x}" "1"
chk "撕裂后能续写 (DL-13.5)" "${l_resume:-x}" "1"

echo
if [ "$fail" -eq 0 ]; then
    echo "==> W25Q64 与日志层正常 ✅"
else
    echo "==> 有 $fail 项不通过 ❌"
fi
exit "$fail"
