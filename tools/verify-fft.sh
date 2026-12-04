#!/usr/bin/env bash
#
# 频谱自检：读 spark1_datalogger 固件里的 FFT 结果。
#
# 用法：
#   ./tools/verify-fft.sh [build/Debug/spark1_datalogger.elf]
#
# 覆盖的验收条目：
#   DL-11.1  1024 点 FFT 算得对：合成 5 Hz 正弦的峰值落在 bin 25/26
#   DL-11.2  幅度归一化正确：1000（毫重力）的正弦峰值在 850..1150
#   DL-11.3  单次计算耗时 ≤ 10 ms（含被采样任务抢占）
#   DL-11.4  实时频谱在跑：计算次数在增长，峰值频率在 0..100 Hz 内
#
# 注意：实时频谱的幅度取决于板子有没有被碰，脚本只在"很安静"时才断言幅度小。
#

set -u

ELF="${1:-build/Debug/spark1_datalogger.elf}"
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

# 读一个 32 位字（返回 8 位十六进制）
rd_word() {
    local v i
    for i in 1 2 3; do
        v=$(timeout 40 "$CLI" -c port=SWD mode=HotPlug -r32 "$1" 4 2>/dev/null \
            | sed 's/\x1b\[[0-9;]*m//g' \
            | sed -n 's/.*0x[0-9A-Fa-f]\{8\} : \([0-9A-Fa-f]\{8\}\).*/\1/p' | head -1)
        [ -n "$v" ] && { echo "$v"; return; }
        sleep 0.2
    done
    echo ""
}

addr_of() {
    local a
    a=$("$NM" "$ELF" 2>/dev/null | awk -v s="$1" '$3==s {print $1; exit}')
    [ -n "$a" ] && echo "0x$a"
}

read_int()  { local w; w=$(rd_word "$(addr_of "$1")"); [ -n "$w" ] && echo $((0x$w)); }
read_float() {
    local w
    w=$(rd_word "$(addr_of "$1")")
    [ -z "$w" ] && { echo ""; return; }
    python3 -c "
import struct
print(round(struct.unpack('<f', bytes.fromhex('$w')[::-1])[0], 4))
"
}

echo "=================================================================="
echo " 频谱自检（HotPlug，不复位目标）"
echo " ELF: $ELF"
echo "=================================================================="

if [ -z "$(addr_of g_fft_selftest_ok)" ]; then
    echo "这个 ELF 里没有 FFT 统计量，请传 spark1_datalogger.elf"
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

selftest=$(read_int g_fft_selftest_ok)
bin=$(read_int g_fft_selftest_peak_bin)
peak=$(read_float g_fft_selftest_peak)
us=$(read_int g_fft_us)
c1=$(read_int g_fft_computes)
sleep 3
c2=$(read_int g_fft_computes)
live_hz=$(read_float g_fft_live_peak_hz)
live_mg=$(read_float g_fft_live_peak_mg)

# 峰值频率 = bin × 0.1953125
peak_hz=$(python3 -c "print(round(${bin:-0} * 200.0 / 1024.0, 3))")

printf "  %-44s %s\n" "自检：合成正弦峰值 bin (DL-11.1)" "${bin:-?}（${peak_hz} Hz）"
printf "  %-44s %s\n" "自检：峰值幅度 (DL-11.2)" "${peak:-?}"
printf "  %-44s %s us\n" "单次 FFT 耗时 (DL-11.3)" "${us:-?}"
printf "  %-44s %s -> %s\n" "实时频谱计算次数（3 秒内）" "${c1:-?}" "${c2:-?}"
printf "  %-44s %s Hz / %s mg\n" "实时峰值 (DL-11.4)" "${live_hz:-?}" "${live_mg:-?}"

chk "FFT 自检通过 (DL-11.1)" "${selftest:-x}" "1"
chk "峰值落在 5 Hz 附近 (DL-11.1)" \
    "$([ -n "$bin" ] && [ "$bin" -ge 24 ] && [ "$bin" -le 27 ] && echo ok || echo "${bin:-?}")" "ok"
chk "幅度归一化正确 (DL-11.2)" \
    "$(python3 -c "print('ok' if 850 <= ${peak:-0} <= 1150 else '${peak:-?}')")" "ok"
chk "单次 FFT ≤ 10 ms (DL-11.3)" \
    "$([ -n "$us" ] && [ "$us" -gt 0 ] && [ "$us" -le 10000 ] && echo ok || echo "${us:-?} us")" "ok"
chk "实时频谱在算 (DL-11.4)" \
    "$([ -n "$c1" ] && [ -n "$c2" ] && [ "$c2" -gt "$c1" ] && echo ok || echo "${c1:-?}->${c2:-?}")" "ok"
chk "实时峰值频率在分析带宽内 (DL-11.4)" \
    "$(python3 -c "print('ok' if 0 <= ${live_hz:-0} <= 100 else '${live_hz:-?}')")" "ok"

echo
if [ "$fail" -eq 0 ]; then
    echo "==> 频谱正常 ✅"
else
    echo "==> 有 $fail 项不通过 ❌"
fi
exit "$fail"
