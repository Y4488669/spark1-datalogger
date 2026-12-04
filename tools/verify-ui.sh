#!/usr/bin/env bash
#
# datalogger 界面自检：读 spark1_datalogger 固件里的统计量。
#
# 用法：
#   ./tools/verify-ui.sh [build/Debug/spark1_datalogger.elf]
#
# 覆盖的验收条目：
#   DL-09.1  三页界面能画，页面计数在增长
#   DL-09.2  单页绘制 ≤ 60 ms
#   DL-09.3  按键状态机自检通过（三页循环、上一页、刷新率切换）
#   DL-09.4  界面绘制不影响采样：投递失败 0、错过截止 0
#   DL-10.4  界面设置持久化：复位后能从 Flash 读回（loaded = 1）
#
# 按键本身（GPIO + 消抖）需要人按，脚本只能验证状态机。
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
echo " datalogger 界面自检（HotPlug，不复位目标）"
echo " ELF: $ELF"
echo "=================================================================="

if [ -z "$(read_sym g_ui_pages)" ]; then
    echo "这个 ELF 里没有界面统计量，请传 spark1_datalogger.elf"
    exit 1
fi

fail=0
chk() {
    if [ "$2" = "$3" ]; then
        printf "  [ OK ] %-42s %s\n" "$1" "$2"
    else
        printf "  [FAIL] %-42s 实际=%s 期望=%s\n" "$1" "${2:-读取失败}" "$3"
        fail=$((fail + 1))
    fi
}

pages1=$(read_sym g_ui_pages)
sleep 2
pages2=$(read_sym g_ui_pages)

selftest=$(read_sym g_ui_selftest_ok)
steps=$(read_sym g_ui_selftest_steps)
frame=$(read_sym g_ui_frame_us)
draw=$(read_sym g_ui_draw_us)
flush=$(read_sym g_ui_flush_us)
clear=$(read_sym g_ui_clear_us)
hz=$(read_sym g_ui_refresh_hz)
err=$(read_sym g_ui_err)
fail_post=$(read_sym g_samp_post_fail)
cfg_loaded=$(read_sym g_ui_cfg_loaded)
overrun=$(read_sym g_samp_overrun)

printf "  %-42s %s\n" "页面计数（2 秒内）" "${pages1:-?} -> ${pages2:-?}"
printf "  %-42s %s Hz\n" "当前刷新率" "${hz:-?}"
printf "  %-42s %s µs = 绘制 %s + 推屏 %s\n" "单页耗时 (DL-09.2)" \
    "${frame:-?}" "${draw:-?}" "${flush:-?}"
printf "  %-42s %s µs（FSMC 整屏填充，硬件下限）\n" "启动时整屏填充" "${clear:-?}"
printf "  %-42s %s 步\n" "按键状态机自检 (DL-09.3)" "${steps:-?}"

chk "页面在持续绘制 (DL-09.1)" \
    "$([ -n "$pages1" ] && [ -n "$pages2" ] && [ "$pages2" -gt "$pages1" ] && echo ok || echo "${pages1:-?}->${pages2:-?}")" "ok"
chk "按键状态机自检通过 (DL-09.3)" "${selftest:-x}" "1"
# 4 页 × 下一页、一次上一页、DOWN 与 UP 各一次 = 7 个事件
chk "状态机走过 7 个事件 (DL-09.3)" "${steps:-x}" "7"
chk "单页 ≤ 60 ms (DL-09.2)" \
    "$([ -n "$frame" ] && [ "$frame" -gt 0 ] && [ "$frame" -le 60000 ] && echo ok || echo "${frame:-?} µs")" "ok"
chk "界面无绘制错误" "${err:-x}" "0"
chk "界面绘制不影响采样投递 (DL-09.4)" "${fail_post:-x}" "0"
chk "界面绘制不影响采样时序 (DL-09.4)" "${overrun:-x}" "0"
# 刚擦过配置扇区时首次启动是"没有配置 → 写默认值"，复位一次再读才公平
if [ "${cfg_loaded:-0}" != "1" ] && [ -n "$(read_sym g_ui_cfg_saves)" ]; then
    timeout 30 "$CLI" -c port=SWD mode=HotPlug -rst >/dev/null 2>&1
    sleep 3
    cfg_loaded=$(read_sym g_ui_cfg_loaded)
fi
chk "界面设置已从 Flash 读回 (DL-10.4)" "${cfg_loaded:-x}" "1"

echo
if [ "$fail" -eq 0 ]; then
    echo "==> 界面状态机与绘制正常 ✅（按键与观感需人确认）"
else
    echo "==> 有 $fail 项不通过 ❌"
fi
exit "$fail"
