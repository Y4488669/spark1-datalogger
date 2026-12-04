#!/usr/bin/env bash
#
# 配置持久化自检：读 cfg_test 固件写在 RAM 里的结果。
#
# 用法：
#   ./tools/verify-cfg.sh [build/Debug/cfg_test.elf]
#
# 覆盖的验收条目：
#   DL-10.1  写完能原样读回
#   DL-10.2  掉电写了半条（CRC 错）时回退到上一条有效记录
#   DL-10.3  写满整个扇区后自动擦除，擦除后仍能读回最新一条
#   DL-10.5  擦除次数与保存次数符合预期（扇区容量换算）
#
# ⚠️ 这个固件会擦写 Flash 最后一个扇区（0x080E0000，128 KB），
#    跑完它会清掉 datalogger 存的配置。
#

set -u

ELF="${1:-build/Debug/cfg_test.elf}"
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
echo " 配置持久化自检（HotPlug，不复位目标）"
echo " ELF: $ELF"
echo "=================================================================="

if [ -z "$(read_sym g_t_done)" ]; then
    echo "这个 ELF 里没有 cfg_test 的结果变量，请传 cfg_test.elf"
    exit 1
fi

fail=0
chk() {
    if [ "$2" = "$3" ]; then
        printf "  [ OK ] %-44s %s\n" "$1" "$2"
    else
        printf "  [FAIL] %-44s 实际=%s 期望=%s\n" "$1" "${2:-读取失败}" "$3"
        fail=$((fail + 1))
    fi
}

done_flag=$(read_sym g_t_done)
empty_ok=$(read_sym g_t_empty_ok)
rt_ok=$(read_sym g_t_roundtrip_ok)
torn_ok=$(read_sym g_t_torn_ok)
after_erase=$(read_sym g_t_after_erase_ok)
saves=$(read_sym g_t_saves)
erases=$(read_sym g_t_erases)

printf "  %-44s %s\n" "自检是否跑完" "${done_flag:-?}"
printf "  %-44s %s\n" "保存次数 / 擦除次数" "${saves:-?} / ${erases:-?}"

chk "自检跑完" "${done_flag:-x}" "1"
chk "擦除后加载返回空 (DL-10.1)" "${empty_ok:-x}" "1"
chk "写进去能原样读回 (DL-10.1)" "${rt_ok:-x}" "1"
chk "CRC 坏的记录被跳过、回退上一条 (DL-10.2)" "${torn_ok:-x}" "1"
chk "写满后擦除、仍能读回最新一条 (DL-10.3)" "${after_erase:-x}" "1"
# 128 KB / 216 字节 ≈ 606 条；允许 ±10%
chk "保存次数符合扇区容量 (DL-10.5)" \
    "$([ -n "$saves" ] && [ "$saves" -ge 540 ] && [ "$saves" -le 670 ] && echo ok || echo "${saves:-?}")" "ok"
chk "发生了擦除 (DL-10.3)" \
    "$([ -n "$erases" ] && [ "$erases" -ge 2 ] && echo ok || echo "${erases:-?}")" "ok"

echo
if [ "$fail" -eq 0 ]; then
    echo "==> 配置持久化正常 ✅"
else
    echo "==> 有 $fail 项不通过 ❌"
fi
exit "$fail"
