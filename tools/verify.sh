#!/usr/bin/env bash
#
# 运行时自检：在不复位目标板的前提下，读取 uC/OS-II 与 GPIO 的真实状态，
# 用来验证移植是否成功。
#
# 关键点：必须用 mode=HotPlug
#   - 普通 -c port=SWD 会先复位再 halt，读到的全是"刚复位、.bss 还没清"的残留 RAM
#     （典型症状：VTOR=0、RCC 停在 HSI 默认值、OS 变量却"有值"）
#   - mode=HotPlug 直接挂到运行中的核上，不复位
#
# 用法： ./tools/verify.sh [build/Debug/spark1_ucos_ii_led.elf]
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
[ -x "$CLI" ] || { echo "找不到 STM32_Programmer_CLI，请设置 STM32_PROGRAMMER_CLI"; exit 1; }
[ -x "$NM"  ] || { echo "找不到 arm-none-eabi-nm，请设置 ARM_NM"; exit 1; }
[ -f "$ELF" ] || { echo "找不到 ELF: $ELF（先编译）"; exit 1; }

# 读 32 位内存（HotPlug，不复位）
rd() {
    timeout 40 "$CLI" -c port=SWD mode=HotPlug -r32 "$1" "$2" 2>/dev/null \
        | sed -n 's/.*0x[0-9A-Fa-f]\{8\} : \([0-9A-Fa-f]\{8\}.*\)/\1/p'
}
# 一次读 4 字节并返回十进制
rd32() {
    local v
    v=$(rd "$1" 4 | awk '{print $1}')
    [ -n "$v" ] && echo $((0x$v)) || echo ""
}
sym() { "$NM" "$ELF" 2>/dev/null | awk -v s="$1" '$3==s {print $1; exit}'; }

echo "=================================================================="
echo " 星火一号 uC/OS-II 移植自检（HotPlug，不复位目标）"
echo " ELF: $ELF"
echo "=================================================================="

fail=0
chk() { # chk <描述> <实际> <期望>
    if [ "$2" = "$3" ]; then
        printf "  [ OK ] %-34s %s\n" "$1  " "$2"
    else
        printf "  [FAIL] %-34s 实际=%s  期望=%s\n" "$1  " "${2:-读取失败}" "$3"
        fail=$((fail+1))
    fi
}

# ---------------------------------------------------------------- 时钟
echo
echo "--- 时钟 / 节拍 ---"
vtor=$(rd32 0xE000ED08)
printf "  %-34s 0x%08x  %s\n" "VTOR" "$vtor" \
    "$( [ "$vtor" = "134217728" ] && echo '(0x08000000, SystemInit 已执行)' || echo '⚠ 不是 0x08000000' )"
[ "$vtor" = "134217728" ] || fail=$((fail+1))

cfgr=$(rd32 0x40023808)
sw=$(( cfgr & 3 )); sws=$(( (cfgr >> 2) & 3 ))
p1=$(( (cfgr >> 10) & 7 )); p2=$(( (cfgr >> 13) & 7 ))
printf "  %-34s CFGR=0x%06x  SW=%d SWS=%d PPRE1=%d PPRE2=%d\n" "RCC->CFGR" "$cfgr" "$sw" "$sws" "$p1" "$p2"
chk "SYSCLK = PLL (需 SW=2 SWS=2)" "$sw/$sws" "2/2"

sc=$(sym SystemCoreClock)
scc=$(rd32 "0x$sc")
printf "  %-34s %s Hz\n" "SystemCoreClock" "$scc"
chk "主频 ≈ 168MHz (±1MHz)" "$( [ -n "$scc" ] && [ "$scc" -gt 167000000 ] && [ "$scc" -lt 169000000 ] && echo yes || echo no )" "yes"

load=$(rd32 0xE000E014)
printf "  %-34s %s  (168MHz/1000 = 167999)\n" "SysTick->LOAD" "$load"
chk "SysTick 节拍 = 1kHz" "$( [ "$load" = "167999" ] && echo 1kHz || echo "reload=$load" )" "1kHz"

# ---------------------------------------------------------------- GPIO
echo
echo "--- LED GPIO (PF11 蓝 / PF12 红，共阳低电平点亮) ---"
en=$(rd32 0x40023830)
printf "  %-34s AHB1ENR=0x%08x  GPIOFEN=%d\n" "RCC->AHB1ENR" "$en" "$(( (en >> 5) & 1 ))"
chk "GPIOF 时钟已使能" "$(( (en >> 5) & 1 ))" "1"

moder=$(rd32 0x40021400)
m11=$(( (moder >> 22) & 3 )); m12=$(( (moder >> 24) & 3 ))
chk "PF11/PF12 均为输出模式" "$m11/$m12" "1/1"

# ---------------------------------------------------------------- uC/OS-II
echo
echo "--- uC/OS-II 内核状态 ---"
base=$(sym OSIdleCtr)                    # OSIdleCtr, OSTaskCtr, OSRunning, OSRdyTbl...
# base+4 起的 4 字节里：byte0=OSTaskCtr, byte1=OSRunning
taskctr=$(rd32 $(printf '0x%x' $(( 0x$base + 4 ))))
taskctr=$(( taskctr & 0xFF ))
running=$(rd32 $(printf '0x%x' $(( 0x$base + 5 ))))
running=$(( running & 0xFF ))
chk "OSRunning" "$running" "1"
chk "OSTaskCtr (idle+stat+LED)" "$taskctr" "3"

idle1=$(rd32 "0x$base")
idle2=$(rd32 "0x$base")
chk "空闲任务在跑 (OSIdleCtr 递增)" "$( [ -n "$idle2" ] && [ "$idle2" -gt "$idle1" ] && echo yes || echo no )" "yes"

statrdy=$(rd32 $(printf '0x%x' $(( 0x$(sym OSStatRdy) ))))
chk "OSStatRdy (OSStatInit 已完成)" "$statrdy" "1"
cpu=$(rd32 $(printf '0x%x' $(( 0x$(sym OSCPUUsage) ))))
printf "  %-34s %s %%\n" "OSCPUUsage" "${cpu:-?}"

# LED 任务延时计数值应在 0..500 之间（500ms @1kHz）
tcb=$(rd32 $(printf '0x%x' $(( 0x$(sym OSTCBPrioTbl) + 4*4 ))))
if [ -n "$tcb" ]; then
    dly=$(rd32 $(printf '0x%x' $(( tcb + 32 ))))   # OSTCBDly 在 TCB 偏移 32
    dly=$(( dly & 0xFFFF ))
    printf "  %-34s %s\n" "Task_LED.OSTCBDly (0..500)" "$dly"
    chk "LED 任务在 OSTimeDly(500) 循环里" "$( [ "$dly" -le 500 ] && echo yes || echo no )" "yes"
fi

# ---------------------------------------------------------------- LED
echo
echo "--- LED 实际输出（ODR，连采 12 次约 4 秒）---"
declare -A seen
for i in $(seq 1 12); do
    odr=$(rd32 0x40021414)
    [ -z "$odr" ] && continue
    r=$(( (odr >> 12) & 1 )); b=$(( (odr >> 11) & 1 ))
    printf "    ODR=0x%08x  红=%s 蓝=%s\n" "$odr" \
        "$( [ $r -eq 0 ] && echo 亮 || echo 灭 )" "$( [ $b -eq 0 ] && echo 亮 || echo 灭 )"
    seen["$r$b"]=1
done
n=${#seen[@]}
chk "采集到 $n 种 LED 状态 (>=2 说明在闪)" "$( [ "$n" -ge 2 ] && echo yes || echo no )" "yes"

echo
if [ "$fail" -eq 0 ]; then
    echo "==> 全部通过：uC/OS-II 在 STM32F407 上正常运行 ✅"
else
    echo "==> 有 $fail 项不通过 ❌"
fi
exit "$fail"
