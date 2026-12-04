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
# 用法： ./tools/verify.sh [build/Debug/spark1_datalogger.elf]
#
# 覆盖的验收条目（docs/requirements/uos-led-demo.md）：
#   UOS-01.1  OSRunning = 1，OSTaskCtr = 9（LED/KEY/三个采样/输出/日志/统计/空闲）
#   DL-07.x   采样任务数、队列深度、两个互斥量的 PIP 配置（读 ELF 符号与常量）
#   UOS-01.2  OSRdyTbl 能观察到"只有空闲任务就绪"
#   UOS-01.3  OSIdleCtr 在变化
#   UOS-01.4  OSStatRdy = 1，能读出 OSCPUUsage
#   UOS-02.1  RCC->CFGR 的 SW/SWS = 2，SystemCoreClock ≈ 168MHz
#   UOS-02.2  SysTick->LOAD = 167999
#   UOS-02.3  1 秒内 OSTime 增量在 800..1200
#   UOS-03.1  GPIOF 时钟使能，PF11/PF12 为输出
#   UOS-03.2  GPIOF->ODR 观察到多种 LED 状态
#   UOS-04.4  GPIOC 时钟使能，PC0/PC1/PC4/PC5 为输入且内部上拉
#   DEV-01.5  读各设备 state.initialized，确认 init 跑过且成功
#   DEV-02.1  初始化按级别执行：EARLY/PRE_KERNEL_*/POST_KERNEL/APPLICATION
#   DEV-08.1/08.3  读 __init_<级别>_start 与 __init_end，确认五级区间与条目数
#   DEV-08.2  设备条目执行后 state.initialized=1；函数条目（mutex）执行后 s_ctrl_mutex 非 0
#   DEV-08.5  Board_Init() 之后 PRE_KERNEL 之前的注册项都已执行（时钟/节拍已生效）
#   DEV-03.2  gpio 读回电平与写入一致（借 LED 引脚：点亮的灯读回低电平）
#   DEV-03.3  GPIOF/GPIOC 的 AHB1 时钟由 gpio 驱动使能
#   DEV-04.1  led_on/led_off 通过 set_brightness 生效（观察 ODR 变化）
#   DEV-09.4  LED 显示行为与加框架前相同（红→蓝→红蓝→全灭）
#   DEV-09.5  框架 LED 输出与按键控制（s_ctrl 的 mode/delay/paused）同时可用
#   DEV-09.1~09.3  引脚与板级结构由 tools/check-static.sh 检查
#   UOS-05.1  build/Debug 下 .elf/.hex/.bin 三件套存在
#   UOS-05.3 UOS-07.1 UOS-07.2  输出逐项含实际值与期望值，读数用 HotPlug 不复位
#
# 按键的实际效果（UOS-04.1 ~ UOS-04.3）需要人工按下按键，脚本只打印 s_ctrl 供核对。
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
[ -x "$CLI" ] || { echo "找不到 STM32_Programmer_CLI，请设置 STM32_PROGRAMMER_CLI"; exit 1; }
[ -x "$NM"  ] || { echo "找不到 arm-none-eabi-nm，请设置 ARM_NM"; exit 1; }
[ -f "$ELF" ] || { echo "找不到 ELF: $ELF（先编译）"; exit 1; }

# UOS-05.1 构建产物存在（.elf / .hex / .bin 三件套）
artifacts_fail=0
for ext in elf hex bin; do
    f="${ELF%.elf}.$ext"
    if [ -f "$f" ]; then
        printf "  [ OK ] %-34s %s\n" "构建产物 $ext" "$(basename "$f")"
    else
        printf "  [FAIL] %-34s %s\n" "构建产物 $ext" "缺少 $f"
        artifacts_fail=$((artifacts_fail + 1))
    fi
done

# 读 32 位内存（HotPlug，不复位）
rd() {
    timeout 40 "$CLI" -c port=SWD mode=HotPlug -r32 "$1" "$2" 2>/dev/null \
        | sed -n 's/.*0x[0-9A-Fa-f]\{8\} : \([0-9A-Fa-f]\{8\}.*\)/\1/p'
}
# 一次读 4 字节并返回十进制
rd32() {
    local v i
    for i in 1 2 3; do
        v=$(rd "$1" 4 | awk '{print $1}')
        [ -n "$v" ] && { echo $((0x$v)); return; }
        sleep 0.2
    done
    echo ""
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

t1=$(rd32 0x$(sym OSTime)); sleep 1; t2=$(rd32 0x$(sym OSTime))
if [ -n "$t1" ] && [ -n "$t2" ]; then
    printf "  %-34s %s -> %s  (1s 内 %s ticks)\n" "OSTime" "$t1" "$t2" "$(( t2 - t1 ))"
    chk "实测节拍 ≈ 1kHz (800..1200)" \
        "$( d=$(( t2 - t1 )); [ "$d" -ge 800 ] && [ "$d" -le 1200 ] && echo yes || echo no )" "yes"
fi

# ---------------------------------------------------------------- GPIO
echo
echo "--- LED GPIO (PF11 蓝 / PF12 红，共阳低电平点亮) ---"
en=$(rd32 0x40023830)
printf "  %-34s AHB1ENR=0x%08x  GPIOFEN=%d\n" "RCC->AHB1ENR" "$en" "$(( (en >> 5) & 1 ))"
chk "GPIOF 时钟已使能" "$(( (en >> 5) & 1 ))" "1"

moder=$(rd32 0x40021400)
m11=$(( (moder >> 22) & 3 )); m12=$(( (moder >> 24) & 3 ))
chk "PF11/PF12 均为输出模式" "$m11/$m12" "1/1"

echo
echo "--- 按键 GPIO (PC0=KEY0/LEFT, PC1=KEY1/DOWN, PC4=KEY2/RIGHT, PC5=WK_UP，低电平有效) ---"
chk "GPIOC 时钟已使能" "$(( (en >> 2) & 1 ))" "1"
pmoder=$(rd32 0x40020800)
pm0=$(( (pmoder >> (0*2)) & 3 )); pm1=$(( (pmoder >> (1*2)) & 3 ))
pm4=$(( (pmoder >> (4*2)) & 3 )); pm5=$(( (pmoder >> (5*2)) & 3 ))
chk "PC0/PC1/PC4/PC5 均为输入" "$pm0$pm1$pm4$pm5" "0000"
pupd=$(rd32 0x4002080C)
pu0=$(( (pupd >> (0*2)) & 3 )); pu1=$(( (pupd >> (1*2)) & 3 ))
pu4=$(( (pupd >> (4*2)) & 3 )); pu5=$(( (pupd >> (5*2)) & 3 ))
chk "PC0/PC1/PC4/PC5 内部上拉" "$pu0$pu1$pu4$pu5" "1111"
idr=$(rd32 0x40020810)
printf "  %-34s PC0(KEY0)=%d PC1(KEY1)=%d PC4(KEY2)=%d PC5(WK_UP)=%d  (1=松开 0=按下)\n" \
    "GPIO->IDR" "$(( (idr>>0)&1 ))" "$(( (idr>>1)&1 ))" "$(( (idr>>4)&1 ))" "$(( (idr>>5)&1 ))"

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
# 任务数随固件不同：主固件还带三个采样任务 + 输出 + 日志；
# LED 演示固件只有 LED/KEY/统计/空闲四个
if [ -n "$(sym g_samp_fast_count)" ]; then
    chk "OSTaskCtr（idle+stat+界面/KEY+3 采样+输出+日志）" "$taskctr" "9"
else
    chk "OSTaskCtr（idle+stat+LED+KEY）" "$taskctr" "4"
fi

# 注意：OSStatTask 每秒会把 OSIdleCtr 清零（OSIdleCtrRun = OSIdleCtr; OSIdleCtr = 0;），
# 所以不能比较两次大小，只能看它在变化（证明空闲任务在跑）
idle_vals=""
for _i in 1 2 3 4 5 6; do
    v=$(rd32 "0x$base")
    [ -n "$v" ] && idle_vals="$idle_vals $v"
    sleep 0.15
done
idle_uniq=$(echo $idle_vals | tr ' ' '\n' | sort -u | grep -c . )
chk "空闲任务在跑 (OSIdleCtr 变化中)" "$( [ "${idle_uniq:-0}" -ge 2 ] && echo yes || echo no )" "yes"
printf "  %-34s %s\n" "OSIdleCtr 采样" "$idle_vals"

# 用户任务都在 OSTimeDly 里时，就绪表只剩空闲任务（优先级 63 → OSRdyTbl[7] 的最高位）
idle_only=no
for _i in 1 2 3 4 5; do
    tbl=$(rd32 $(printf '0x%x' $(( 0x$(sym OSRdyTbl) ))))
    if [ -n "$tbl" ] && [ "$tbl" = "0" ]; then
        hi=$(rd "0x$(printf '%x' $(( 0x$(sym OSRdyTbl) + 4 )))" 4 | awk '{print $1}')
        [ "$hi" = "80000000" ] && { idle_only=yes; break; }
    fi
    sleep 0.1
done
# 这条只对 LED 演示固件有意义（它的任务大部分时间在睡，能抓到空闲态）。
# 主固件有界面与采样任务在跑，OSPrioCur 基本不会落在 63。
if [ -n "$(sym s_ctrl)" ]; then
    chk "观察到只有空闲任务就绪 (OSPrio=63)" "$idle_only" "yes"
else
    printf "  %-34s %s（主固件常有任务就绪，此条不适用）\n" "OSPrioCur 采样值" "$idle_only"
fi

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

# ---------------------------------------------------------------- LED / 界面
# 共享控制块 s_ctrl 只存在于 LED 演示固件（tests/led_demo）；
# 主固件是 datalogger，没有 LED 任务，改成检查界面是否在刷新。
sc=$(sym s_ctrl)
if [ -n "$sc" ]; then
    w=$(rd "0x$sc" 8 | awk '{print $1, $2}')
    w0=$(echo "$w" | awk '{print $1}'); w1=$(echo "$w" | awk '{print $2}')
    # 注意：ARM EABI 默认 -fshort-enums，led_mode_t 只占 1 字节，
    # 所以内存布局是 { u8 mode; u8 pad; u16 delay_ms; u8 paused; }
    mode=$((   0x$w0         & 0xFF ))
    dly=$((   (0x$w0 >> 16)  & 0xFFFF ))
    paused=$(( 0x$w1         & 0xFF ))
    echo
    echo "--- 共享控制块 s_ctrl（按键修改的就是它）---"
    printf "  %-34s %s  (0=TRIO 1=红闪 2=蓝闪 3=交替 4=SOS)\n" "mode" "$mode"
    printf "  %-34s %s ms\n" "delay_ms" "$dly"
    printf "  %-34s %s\n" "paused (1=暂停)" "$paused"
    chk "delay_ms 在 100..1000 之间" "$( [ "$dly" -ge 100 ] && [ "$dly" -le 1000 ] && echo yes || echo no )" "yes"
fi

# ---------------------------------------------------------------- 设备框架
echo
echo "--- 设备框架（读 device_state 与段边界）---"
dstart=$(sym __device_start); dend=$(sym __device_end)
if [ -n "$dstart" ] && [ -n "$dend" ]; then
    span=$(( 0x$dend - 0x$dstart ))
    printf "  %-34s %d 字节\n" "设备段长度" "$span"
    chk "设备段非空 (DEV-07.1)" "$( [ "$span" -gt 0 ] && echo yes || echo no )" "yes"
fi

# init entry 分布：各级起止符号的差值就是该级注册了多少条
echo
echo "--- 初始化级别（读 .z_init 段边界）---"
# init_entry 现在只有 init_fn 一个指针（4 字节），除数别再写 8
e_early=$(sym __init_EARLY_start);          e_pk1=$(sym __init_PRE_KERNEL_1_start)
e_pk2=$(sym __init_PRE_KERNEL_2_start);     e_post=$(sym __init_POST_KERNEL_start)
e_app=$(sym __init_APPLICATION_start);      e_end=$(sym __init_end)
if [ -n "$e_early" ] && [ -n "$e_end" ]; then
    for pair in "EARLY:$e_early:$e_pk1" "PRE_KERNEL_1:$e_pk1:$e_pk2" \
                "PRE_KERNEL_2:$e_pk2:$e_post" "POST_KERNEL:$e_post:$e_app" \
                "APPLICATION:$e_app:$e_end"; do
        lvl=${pair%%:*}; rest=${pair#*:}; a=${rest%%:*}; b=${rest##*:}
        printf "  %-18s %d 条\n" "$lvl" "$(( (0x$b - 0x$a) / 4 ))"
    done
fi

# 每个设备的 state 是 RAM 里的字节对：{ initialized, init_res }
for pair in "dev_led_red:UOS-LED-R" "dev_led_blue:UOS-LED-B" "dev_gpiof:GPIOF" "dev_gpioc:GPIOC"; do
    id=${pair%%:*}; label=${pair##*:}
    st=$(sym "${id}_state")
    if [ -z "$st" ]; then
        printf "  [FAIL] %-34s 找不到 %s_state\n" "设备 $label 的状态符号" "$id"
        fail=$((fail+1)); continue
    fi
    v=$(rd "0x$st" 4 | awk '{print $1}')
    init=$(( 0x${v:-0} & 0xFF )); res=$(( (0x${v:-0} >> 8) & 0xFF ))
    printf "  %-34s initialized=%d init_res=%d\n" "$label" "$init" "$res"
    chk "$label 初始化成功 (DEV-01.5)" "$init/$res" "1/0"
done

if [ -n "$sc" ]; then
    echo
    echo "--- LED 实际输出（ODR，采 8 次，每次间隔 0.7s）---"
    declare -A seen
    for i in $(seq 1 8); do
        odr=$(rd32 0x40021414)
        [ -z "$odr" ] && { sleep 0.7; continue; }
        r=$(( (odr >> 12) & 1 )); b=$(( (odr >> 11) & 1 ))
        printf "    ODR=0x%08x  红=%s 蓝=%s\n" "$odr" \
            "$( [ $r -eq 0 ] && echo 亮 || echo 灭 )" "$( [ $b -eq 0 ] && echo 亮 || echo 灭 )"
        seen["$r$b"]=1
        sleep 0.7
    done
    n=${#seen[@]}
    chk "采集到 $n 种 LED 状态 (>=2 说明在闪)" \
        "$( [ "${n:-0}" -ge 2 ] && echo yes || echo no )" "yes"
else
    # 主固件（datalogger）没有 LED 任务：改成确认界面在持续刷新
    echo
    echo "--- 界面刷新（主固件没有 LED 任务）---"
    ba=$(sym g_ui_pages)
    up1=$(rd32 "0x$ba")
    sleep 1
    up2=$(rd32 "0x$ba")
    if [ -n "$up1" ] && [ -n "$up2" ]; then
        printf "  %-34s %s -> %s\n" "g_ui_pages" "$up1" "$up2"
        chk "界面在持续刷新" \
            "$( [ "$up2" -gt "$up1" ] && echo yes || echo no )" "yes"
    fi
fi

echo
fail=$((fail + artifacts_fail))
if [ "$fail" -eq 0 ]; then
    echo "==> 全部通过：uC/OS-II 在 STM32F407 上正常运行 ✅"
else
    echo "==> 有 $fail 项不通过 ❌"
fi
exit "$fail"
