#!/usr/bin/env bash
#
# 采样任务自检：读主固件里采样器写的统计量（不依赖串口）。
#
# 用法：
#   ./tools/verify-sampler.sh [build/Debug/spark1_ucos_ii_led.elf]
#
# 覆盖的验收条目：
#   DL-07.1  三个采样任务在跑，计数按 200 / 10 / 1 Hz 增长
#   DL-07.2  200 Hz 任务实测周期 = 5000 µs，唤醒迟到量在 ±50 µs 内
#   DL-07.3  投递失败 0、消费数 == 生产数（不丢样本）
#   DL-07.4  错过截止时间的次数 0
#   DL-07.5  I²C2 读失败 0（互斥量配置正确，没有 PIP 泄漏）
#
# 板子要静置，什么都别碰。
#

set -u

ELF="${1:-build/Debug/spark1_ucos_ii_led.elf}"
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

read_sym() {
    local a
    a=$(addr_of "$1")
    [ -z "$a" ] && { echo ""; return; }
    rd32 "$a"
}

echo "=================================================================="
echo " 采样任务自检（HotPlug，不复位目标）"
echo " ELF: $ELF"
echo "=================================================================="

if [ -z "$(addr_of g_samp_fast_count)" ]; then
    echo "这个 ELF 里没有采样器的统计量，请传主固件 ELF"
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

# 采样计数是累加的，要隔一秒读两次才能算速率
now_ms() { date +%s%3N; }

f1=$(read_sym g_samp_fast_count)
m1=$(read_sym g_samp_med_count)
s1=$(read_sym g_samp_slow_count)
t1=$(now_ms)
sleep 2
f2=$(read_sym g_samp_fast_count)
m2=$(read_sym g_samp_med_count)
s2=$(read_sym g_samp_slow_count)
t2=$(now_ms)

if [ -z "$f1" ] || [ -z "$f2" ]; then
    echo "读取采样计数失败"; exit 1
fi

# 速率按真实经过时间算：SWD 读取本身要几十到几百毫秒
elapsed_ms=$(( t2 - t1 ))
[ "$elapsed_ms" -le 0 ] && elapsed_ms=3000
fast_hz=$(( (f2 - f1) * 1000 / elapsed_ms ))
med_hz=$(( (m2 - m1) * 1000 / elapsed_ms ))
slow_delta=$(( s2 - s1 ))

posted=$(read_sym g_samp_posted)
consumed=$(read_sym g_samp_consumed)
seq_gap=$(read_sym g_samp_seq_gap)
post_fail=$(read_sym g_samp_post_fail)
overrun=$(read_sym g_samp_overrun)
i2c_err=$(read_sym g_samp_i2c_err)
pmin=$(read_sym g_samp_period_min_us)
pmax=$(read_sym g_samp_period_max_us)
lmin=$(read_sym g_samp_late_min_ns)
lmax=$(read_sym g_samp_late_max_ns)

echo "--- 采样速率（2 秒平均）---"
printf "  %-40s %s Hz\n" "ICM-20608 任务 (DL-07.1)" "$fast_hz"
printf "  %-40s %s Hz\n" "AP3216C 任务 (DL-07.1)" "$med_hz"
printf "  %-40s %s 次 / %s ms\n" "AHT21 任务 (DL-07.1)" "$slow_delta" "$elapsed_ms"

echo "--- 时序（DL-07.2 / DL-07.4）---"
printf "  %-40s %s..%s µs\n" "实测周期范围" "${pmin:-?}" "${pmax:-?}"
printf "  %-40s %s..%s ns\n" "唤醒迟到量范围" "${lmin:-?}" "${lmax:-?}"

echo "--- 队列与错误（DL-07.3 / DL-07.5）---"
printf "  %-40s %s / %s\n" "投递 / 消费" "${posted:-?}" "${consumed:-?}"
printf "  %-40s %s\n" "消费侧序号断号" "${seq_gap:-?}"
printf "  %-40s %s\n" "投递失败" "${post_fail:-?}"
printf "  %-40s %s\n" "错过截止时间" "${overrun:-?}"
printf "  %-40s %s\n" "I²C 读失败" "${i2c_err:-?}"

echo
chk "200 Hz 任务速率 (DL-07.1)" "$([ "$fast_hz" -ge 199 ] && [ "$fast_hz" -le 201 ] && echo ok || echo "$fast_hz")" "ok"
chk "10 Hz 任务速率 (DL-07.1)" "$([ "$med_hz" -ge 9 ] && [ "$med_hz" -le 11 ] && echo ok || echo "$med_hz")" "ok"
# 1 Hz 在 3 秒窗口里应该出现 3 次左右，允许 2..4（节拍与窗口边界都会差一次）
chk "1 Hz 任务速率 (DL-07.1)" \
    "$([ "$slow_delta" -ge 2 ] && [ "$slow_delta" -le 4 ] && echo ok || echo "$slow_delta 次")" "ok"

# 判据：
#   - 周期在 5000 µs ±10（0.2%）：µs 换算本身有 1 µs 量化，再加中断/抢占带来的几微秒
#   - 唤醒迟到量在 ±50 µs（下面单独检查），那才是真正的抖动上限
chk "实测周期为 5000 µs ±10 (DL-07.2)" \
    "$([ "$pmin" -ge 4990 ] && [ "$pmax" -le 5010 ] && echo ok || echo "${pmin}..${pmax}")" "ok"
# 唤醒迟到量：NVIC 与临界区会让个别唤醒晚几微秒，限 ±50 µs
chk "唤醒迟到在 ±50 µs 内 (DL-07.2)" \
    "$([ -n "$lmax" ] && [ "$lmax" -le 50000 ] && echo ok || echo "${lmin}..${lmax} ns")" "ok"

chk "投递失败为 0 (DL-07.3)" "${post_fail:-x}" "0"
# 不能直接比 posted 与 consumed：两者不在同一时刻读，中间还有新样本产生。
# 真正可靠的判据是消费侧看到的序号是否连续（断号 = 队列丢过样本）。
chk "消费侧序号连续，未丢样本 (DL-07.3)" "${seq_gap:-x}" "0"
chk "错过截止时间为 0 (DL-07.4)" "${overrun:-x}" "0"
chk "I²C 读失败为 0 (DL-07.5)" "${i2c_err:-x}" "0"

echo
if [ "$fail" -eq 0 ]; then
    echo "==> 采样时序与队列都正常 ✅"
else
    echo "==> 有 $fail 项不通过 ❌"
fi
exit "$fail"
