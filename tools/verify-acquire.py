#!/usr/bin/env python3
"""采集卡端到端验证：接收一段时间，检查帧完整性、三路速率与时间戳稳定性。

覆盖的验收条目（docs/requirements/datalogger.md）：
  DL-12.1  ICM 相邻帧间隔中位数 = 5000 µs（即 200 Hz）
  DL-12.2  AP3216C ≈ 100 ms（10 Hz）、AHT21 ≈ 1000 ms（1 Hz）
  DL-12.3  固件侧不丢样本：投递失败 0、消费侧序号连续、串口溢出 0
  DL-12.4  ICM 间隔稳定在 5 ms 附近（99% 以上落在 ±1 ms 内）

  注意：PC 侧偶尔会出现 CRC 错或断号，那是 **USB CDC 没有流控** 造成的传输层
  丢失，不是样本丢失——固件侧的三个计数器都为 0 才是"样本没丢"的判据。
  CRC 的意义就在这里：坏帧会被丢掉而不是被当成好数据。

为什么用"相邻帧间隔"算速率而不是"帧数 / 时长"：
  USB CDC 没有流控，开端口之前板子已经在发，ST-Link 会把这段缓冲下来，
  于是收到的帧数与墙钟时长对不上（实测能差 5 倍）。
  相邻帧的时间戳差是设备侧产生的，不受宿主缓冲影响。

用法：
    python3 tools/verify-acquire.py                 # 默认 10 秒
    python3 tools/verify-acquire.py --seconds 20
"""

import argparse
import os
import statistics
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from dl_acquire import Reader  # noqa: E402


def read_sym(elf, name):
    """用 SWD 读固件里的一个 32 位变量（固件侧的真实计数）。"""
    nm_cands = [os.environ.get("ARM_NM"), "arm-none-eabi-nm"]
    base = "/opt/st"
    if os.path.isdir(base):
        for d in sorted(os.listdir(base)):
            if d.startswith("stm32cubeclt"):
                p = f"{base}/{d}/GNU-tools-for-STM32/bin/arm-none-eabi-nm"
                if os.path.exists(p):
                    nm_cands.insert(0, p)
                    break
    nm = next((c for c in nm_cands if c and os.path.exists(c)), None) or "arm-none-eabi-nm"
    try:
        out = subprocess.run([nm, elf], capture_output=True, text=True, timeout=20).stdout
    except Exception:
        return None
    addr = None
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[2] == name:
            addr = parts[0]
            break
    if addr is None:
        return None
    try:
        out = subprocess.run([program_cli(), "-c", "port=SWD", "mode=HotPlug",
                              "-r32", f"0x{addr}", "4"],
                             capture_output=True, text=True, timeout=40).stdout
    except Exception:
        return None
    import re
    for line in out.splitlines():
        m = re.search(r":\s*([0-9A-Fa-f]{8})\s*$", line.strip())
        if m and "0x20" in line:
            return int(m.group(1), 16)
    return None


def program_cli():
    if os.environ.get("STM32_PROGRAMMER_CLI"):
        return os.environ["STM32_PROGRAMMER_CLI"]
    base = "/opt/st"
    if os.path.isdir(base):
        for d in sorted(os.listdir(base)):
            if d.startswith("stm32cubeclt"):
                p = f"{base}/{d}/STM32CubeProgrammer/bin/STM32_Programmer_CLI"
                if os.path.exists(p):
                    return p
    return "STM32_Programmer_CLI"


def reset_target():
    """SWD 复位板子：必须用 HotPlug，默认连接会先复位再 halt。"""
    try:
        out = subprocess.run([program_cli(), "-c", "port=SWD", "mode=HotPlug", "-rst"],
                             capture_output=True, timeout=30, text=True)
        return out.returncode == 0
    except Exception:
        return False


def stats(values):
    if not values:
        return (0, 0)
    med = statistics.median(values)
    worst = max(abs(v - med) for v in values)
    return (med, worst)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default="/dev/ttyACM0")
    ap.add_argument("--seconds", type=float, default=10.0)
    args = ap.parse_args()

    fail = 0

    def chk(name, ok, detail=""):
        nonlocal fail
        print(f"  [{' OK ' if ok else 'FAIL'}] {name:<42} {detail}")
        if not ok:
            fail += 1

    print("=" * 70)
    print(" 采集卡端到端验证")
    print("=" * 70)

    r = Reader(args.port, 115200)
    if not reset_target():
        print("  （复位失败，用当前运行的固件继续）")
    time.sleep(1.5)                 # 等板子起来

    r.run(args.seconds)
    r.close()

    icm_med, icm_worst = stats(r.deltas.get(0, []))
    icm_d = r.deltas.get(0, [])
    icm_in_band = sum(1 for d in icm_d if abs(d - 5000) <= 1000)
    icm_band_pct = (100.0 * icm_in_band / len(icm_d)) if icm_d else 0.0
    ap_med, _ = stats(r.deltas.get(1, []))
    aht_med, _ = stats(r.deltas.get(2, []))

    print(f"  收到 {r.frames} 帧：ICM {r.by_src.get(0, 0)}、AP {r.by_src.get(1, 0)}、"
          f"AHT {r.by_src.get(2, 0)}")
    print(f"  间隔中位数：ICM {icm_med} µs（{1000000 / icm_med:.1f} Hz）"
          if icm_med else "  间隔中位数：无数据", end="")
    print(f"、AP {ap_med} µs、AHT {aht_med} µs")
    print(f"  ICM 间隔落在 5 ms±1 ms 内的比例（DL-12.4）：{icm_band_pct:.1f}%")

    # 固件侧的真实计数：这几项才是"样本有没有丢"的判据
    elf = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                       "..", "build", "Debug", "spark1_datalogger.elf")
    fw_post_fail = read_sym(elf, "g_samp_post_fail")
    fw_seq_gap = read_sym(elf, "g_samp_seq_gap")
    fw_overflow = read_sym(elf, "g_proto_overflow")
    print(f"  固件侧：投递失败 {fw_post_fail}、消费侧断号 {fw_seq_gap}、"
          f"串口溢出 {fw_overflow}")
    print(f"  传输层（USB CDC 无流控，仅供参考）：CRC 错 {r.bad_crc}、"
          f"长度异常 {r.bad_len}、PC 侧断号 {r.seq_gaps}")
    print()

    chk("ICM 200 Hz (DL-12.1)", abs(icm_med - 5000) <= 10,
        f"{icm_med} µs / {1000000 / icm_med:.1f} Hz" if icm_med else "无数据")
    chk("AP3216C 10 Hz (DL-12.2)", abs(ap_med - 100000) <= 2000,
        f"{ap_med} µs" if ap_med else "无数据")
    chk("AHT21 1 Hz (DL-12.2)", abs(aht_med - 1000000) <= 20000,
        f"{aht_med} µs" if aht_med else "无数据")
    chk("固件侧投递失败 0 (DL-12.3)", fw_post_fail == 0, str(fw_post_fail))
    chk("固件侧消费侧断号 0 (DL-12.3)", fw_seq_gap == 0, str(fw_seq_gap))
    chk("固件侧串口溢出 0 (DL-12.3)", fw_overflow == 0, str(fw_overflow))
    chk("ICM 间隔 99% 落在 5 ms±1 ms (DL-12.4)", icm_band_pct >= 99.0,
        f"{icm_band_pct:.1f}%")

    print()
    if fail == 0:
        print("==> 采集卡链路正常 ✅")
    else:
        print(f"==> 有 {fail} 项不通过 ❌")
    return fail


if __name__ == "__main__":
    sys.exit(main())
