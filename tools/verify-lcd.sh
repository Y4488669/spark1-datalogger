#!/usr/bin/env bash
#
# 显示屏自检：读 lcd_test 固件写在 RAM 里的测量结果。
#
# 用法：
#   ./tools/verify-lcd.sh [build/Debug/lcd_test.elf]
#
# 覆盖的验收条目：
#   DL-08.1  面板在刷新：TE（撕裂同步）脚每秒约 60 个脉冲
#   DL-08.2  全屏填色一帧 ≤ 20 ms（≥50 fps）
#   DL-08.3  条带画布画满一页 ≤ 33 ms（≥30 fps）
#   DL-08.5  驱动没有返回错误
#
# 说明：这块板子的 LCD 读通路读回恒定 0x80（浮空特征），所以"写进去的像素
# 能不能读回来"没法自动验证；DL-08.1 用 TE 引脚代替它作为"屏真的在跑"的证据。
#

set -u

ELF="${1:-build/Debug/lcd_test.elf}"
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
echo " 显示屏自检（HotPlug，不复位目标）"
echo " ELF: $ELF"
echo "=================================================================="

if [ -z "$(read_sym g_lcd_te_edges)" ]; then
    echo "这个 ELF 里没有 lcd_test 的测量变量，请传 lcd_test.elf"
    exit 1
fi

fail=0
chk() {
    if [ "$2" = "$3" ]; then
        printf "  [ OK ] %-40s %s\n" "$1" "$2"
    else
        printf "  [FAIL] %-40s 实际=%s 期望=%s\n" "$1" "${2:-读取失败}" "$3"
        fail=$((fail + 1))
    fi
}

ready=$(read_sym g_lcd_ready)
te=$(read_sym g_lcd_te_edges)
te_ms=$(read_sym g_lcd_te_window_ms)
frame_us=$(read_sym g_lcd_frame_us)
page_us=$(read_sym g_gfx_page_us)
pages=$(read_sym g_gfx_pages)
errs=$(read_sym g_lcd_err)
frames=$(read_sym g_lcd_frames)

printf "  %-40s %s\n" "设备就绪" "${ready:-?}"
printf "  %-40s %s 个 / %s ms\n" "TE 脉冲 (DL-08.1)" "${te:-?}" "${te_ms:-?}"
printf "  %-40s %s µs（%s fps）\n" "全屏填色一帧 (DL-08.2)" \
    "${frame_us:-?}" "$([ -n "${frame_us:-}" ] && [ "$frame_us" -gt 0 ] && echo $((1000000 / frame_us)) || echo '?')"
printf "  %-40s %s µs（%s fps）\n" "条带画布一整页 (DL-08.3)" \
    "${page_us:-?}" "$([ -n "${page_us:-}" ] && [ "$page_us" -gt 0 ] && echo $((1000000 / page_us)) || echo '?')"
printf "  %-40s %s 页 / %s 次填色\n" "已画" "${pages:-?}" "${frames:-?}"
printf "  %-40s %s\n" "驱动错误 (DL-08.5)" "${errs:-?}"

chk "设备就绪" "${ready:-x}" "1"
# TE 是面板自己的帧同步输出：60 Hz 面板在 1 秒窗口里应接近 60 个脉冲
chk "TE 约 60 Hz，面板在刷新 (DL-08.1)" \
    "$([ -n "$te" ] && [ "$te" -ge 50 ] && [ "$te" -le 70 ] && echo ok || echo "${te:-?} 个")" "ok"
chk "全屏填色 ≤ 20 ms (DL-08.2)" \
    "$([ -n "$frame_us" ] && [ "$frame_us" -gt 0 ] && [ "$frame_us" -le 20000 ] && echo ok || echo "${frame_us:-?} µs")" "ok"
chk "画布一整页 ≤ 33 ms (DL-08.3)" \
    "$([ -n "$page_us" ] && [ "$page_us" -gt 0 ] && [ "$page_us" -le 33000 ] && echo ok || echo "${page_us:-?} µs")" "ok"
chk "gfx 已经画过页 (DL-08.3)" \
    "$([ -n "$pages" ] && [ "$pages" -ge 1 ] && echo ok || echo "${pages:-?}")" "ok"
chk "驱动无错误 (DL-08.5)" "${errs:-x}" "0"

echo
if [ "$fail" -eq 0 ]; then
    echo "==> 显示屏通路正常 ✅"
else
    echo "==> 有 $fail 项不通过 ❌"
fi
exit "$fail"
