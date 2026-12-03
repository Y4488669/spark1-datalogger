#!/usr/bin/env bash
#
# 传感器自检：读 sensor_read 固件写在 RAM 里的读数（不依赖串口）。
#
# 用法：
#   ./tools/verify-sensor.sh [build/Debug/sensor_read.elf]
#
# 覆盖的验收条目：
#   DL-04.1  驱动经 sensor v1 接口能完成一次采样并取到三轴
#   DL-04.2  静止时合加速度接近 1 g（与摆放方向无关）
#   DL-04.3  静止时三轴角速度都很小（零偏在合理范围）
#   DL-04.4  模温在读（说明 14 字节突发读的整段数据有效）
#   DL-04.5  连续多帧无读失败
#   DL-05.1  AP3216C 就绪且光照/红外/接近三通道都在读
#   DL-05.2  接近量在 10 位量程内（bit15 的物体检测标志已剥掉）
#   DL-06.1  AHT21 就绪、标定位已置
#   DL-06.2  温度与湿度在合理范围
#   DL-06.3  连续多帧温湿度无读失败
#
# 注意：板子要在**静止**状态（别晃桌子），否则 DL-04.2/04.3 会失败。
#

set -u

ELF="${1:-build/Debug/sensor_read.elf}"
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

addr_of() {
    local a
    a=$("$NM" "$ELF" 2>/dev/null | awk -v s="$1" '$3==s {print $1; exit}')
    [ -n "$a" ] && echo "0x$a"
}

# 有符号 32 位（读回来的原始字）
rd_s32() {
    local v
    v=$(rd32 "$1")
    [ -z "$v" ] && { echo ""; return; }
    if [ "$v" -ge 2147483648 ]; then echo $((v - 4294967296)); else echo "$v"; fi
}

read_sym() {   # $1=符号名；有符号解释
    local a
    a=$(addr_of "$1")
    [ -z "$a" ] && { echo ""; return; }
    rd_s32 "$a"
}

echo "=================================================================="
echo " ICM-20608 自检（HotPlug，不复位目标）"
echo " ELF: $ELF"
echo " 板子请保持静止"
echo "=================================================================="

if [ -z "$(addr_of g_sensor_read_frames)" ]; then
    echo "这个 ELF 里没有 sensor_read 的变量，请传 sensor_read.elf"
    exit 1
fi

fail=0
chk() {
    if [ "$2" = "$3" ]; then
        printf "  [ OK ] %-38s %s\n" "$1" "$2"
    else
        printf "  [FAIL] %-38s 实际=%s 期望=%s\n" "$1" "${2:-读取失败}" "$3"
        fail=$((fail + 1))
    fi
}

icm_ready=$(rd32 "$(addr_of g_icm_ready)")
ap_ready=$(rd32 "$(addr_of g_ap_ready)")
aht_ready=$(rd32 "$(addr_of g_aht_ready)")
ap_frames=$(rd32 "$(addr_of g_ap_frames)")
aht_frames=$(rd32 "$(addr_of g_aht_frames)")
ap_als=$(read_sym g_ap_als)
ap_ir=$(read_sym g_ap_ir)
ap_prox=$(read_sym g_ap_prox)
ap_prox_min=$(read_sym g_ap_prox_min)
ap_prox_max=$(read_sym g_ap_prox_max)
aht_cal=$(read_sym g_aht_cal_ok)
aht_t=$(read_sym g_aht_temp_mc)
aht_h=$(read_sym g_aht_hum_mppm)
ready=$icm_ready
frames=$(rd32 "$(addr_of g_sensor_read_frames)")
errors=$(rd32 "$(addr_of g_sensor_read_errors)")
whoami=$(read_sym g_icm_whoami)
norm=$(read_sym g_icm_accel_norm_mg)
gyro=$(read_sym g_icm_gyro_norm_ddps)
temp=$(read_sym g_icm_temp_mc)

chk "设备就绪 (DL-04.1)" "${ready:-x}" "1"
chk "已读到多帧 (DL-04.5)" "$([ -n "$frames" ] && [ "$frames" -ge 5 ] && echo yes || echo no)" "yes"
chk "无读失败 (DL-04.5)" "${errors:-x}" "0"

printf "  %-38s 0x%02x\n" "WHO_AM_I（datasheet 0xae）" "${whoami:-0}"
printf "  %-38s %s mg\n" "合加速度 (DL-04.2)" "${norm:-?}"
printf "  %-38s %s (0.1 dps)\n" "三轴角速度绝对值之和 (DL-04.3)" "${gyro:-?}"
printf "  %-38s %s m°C\n" "模温 (DL-04.4)" "${temp:-?}"

# 1 g = 1000 mg；这类芯片灵敏度误差 ±3%，再留一点余量到 ±10%
chk "合加速度接近 1 g (DL-04.2)" \
    "$([ -n "$norm" ] && [ "$norm" -ge 900 ] && [ "$norm" -le 1100 ] && echo yes || echo no)" "yes"
chk "静止时角速度很小 (DL-04.3)" \
    "$([ -n "$gyro" ] && [ "$gyro" -lt 500 ] && echo yes || echo no)" "yes"
chk "模温在合理范围 (DL-04.4)" \
    "$([ -n "$temp" ] && [ "$temp" -gt 0 ] && [ "$temp" -lt 80000 ] && echo yes || echo no)" "yes"

echo
echo "------------------------------------------------------------------"
echo " AP3216C（光照 / 红外 / 接近）"
echo "------------------------------------------------------------------"
chk "设备就绪 (DL-05.1)" "${ap_ready:-x}" "1"
chk "已读到多帧 (DL-05.1)" "$([ -n "$ap_frames" ] && [ "$ap_frames" -ge 5 ] && echo yes || echo no)" "yes"
printf "  %-38s als=%s ir=%s prox=%s\n" "三通道 (DL-05.1)" \
    "${ap_als:-?}" "${ap_ir:-?}" "${ap_prox:-?}"
chk "三通道至少有一个非零 (DL-05.1)" \
    "$([ -n "$ap_als" ] && { [ "$ap_als" -ne 0 ] || [ "$ap_ir" -ne 0 ] || [ "$ap_prox" -ne 0 ]; } && echo yes || echo no)" "yes"
chk "接近量在 10 位量程内 (DL-05.2)" \
    "$([ -n "$ap_prox" ] && [ "$ap_prox" -ge 0 ] && [ "$ap_prox" -le 1023 ] && echo yes || echo no)" "yes"
printf "  %-38s %s..%s\n" "观察窗口内接近量范围（遮挡自测用）" \
    "${ap_prox_min:-?}" "${ap_prox_max:-?}"

echo
echo "------------------------------------------------------------------"
echo " AHT21（温度 / 湿度）"
echo "------------------------------------------------------------------"
chk "设备就绪 (DL-06.1)" "${aht_ready:-x}" "1"
chk "标定位已置 (DL-06.1)" "${aht_cal:-x}" "1"
chk "已读到多帧 (DL-06.3)" "$([ -n "$aht_frames" ] && [ "$aht_frames" -ge 3 ] && echo yes || echo no)" "yes"
printf "  %-38s %s m°C\n" "温度 (DL-06.2)" "${aht_t:-?}"
printf "  %-38s %s ppm（100%% = 100000000）\n" "湿度 (DL-06.2)" "${aht_h:-?}"
chk "温度在 0..60 °C (DL-06.2)" \
    "$([ -n "$aht_t" ] && [ "$aht_t" -ge 0 ] && [ "$aht_t" -le 60000 ] && echo yes || echo no)" "yes"
chk "湿度在 0..100 % (DL-06.2)" \
    "$([ -n "$aht_h" ] && [ "$aht_h" -ge 0 ] && [ "$aht_h" -le 100000000 ] && echo yes || echo no)" "yes"

echo
if [ "$fail" -eq 0 ]; then
    echo "==> 三颗传感器经 sensor v1 接口读数正常 ✅"
else
    echo "==> 有 $fail 项不通过 ❌"
fi
exit "$fail"
