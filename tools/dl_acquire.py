#!/usr/bin/env python3
"""采集卡接收工具：从 ST-Link 虚拟串口读帧、校验 CRC、统计丢帧。

帧格式（小端）：A5 5A | type | len_lo len_hi | payload | crc32
crc32 覆盖 type + len + payload（IEEE 802.3）。

用法：
    python3 tools/dl_acquire.py                # 读 10 秒
    python3 tools/dl_acquire.py --seconds 30
    python3 tools/dl_acquire.py --port /dev/ttyACM0 --json
"""

import argparse
import json
import struct
import sys
import time
import zlib

SYNC = b"\xa5\x5a"
TYPE_SAMPLE = 0x01
TYPE_STATUS = 0x02

SRC_NAMES = {0: "icm", 1: "ap", 2: "aht"}


class Reader:
    """从串口字节流里切帧。"""

    def __init__(self, port, baud):
        import serial  # 延迟导入，便于 --help 在没有 pyserial 时也能用

        self.ser = serial.Serial(port, baud, timeout=0.2)
        self.buf = bytearray()
        self.frames = 0
        self.bad_crc = 0
        self.bad_len = 0
        self.status = []
        self.by_src = {0: 0, 1: 0, 2: 0}
        self.last_seq = {}
        self.seq_gaps = 0
        self.first_t = None
        self.last_t = None
        # 板子的时间戳是 32 位微秒，168 MHz 下 25.6 秒回绕一次。
        # 接收端把它展开成单调时间：新值比上次小就认为跨过一次回绕。
        self._t_prev = None
        self._t_hi = 0
        self._t_first = None
        self._t_last = None
        self.samples = []
        self._src_t = {}
        self.deltas = {}

    def close(self):
        self.ser.close()

    def _feed(self, data):
        self.buf.extend(data)

    def parse(self):
        """尽量多地解析缓冲区里的完整帧。"""
        while True:
            i = self.buf.find(SYNC)
            if i < 0:
                # 没有同步头：只保留最后一个字节，防止半截同步头被丢掉
                if len(self.buf) > 1:
                    del self.buf[:-1]
                return
            if i > 0:
                del self.buf[:i]
            if len(self.buf) < 5:
                return

            ftype = self.buf[2]
            length = self.buf[3] | (self.buf[4] << 8)
            if length > 512:
                self.bad_len += 1
                del self.buf[:1]
                continue
            total = 5 + length + 4
            if len(self.buf) < total:
                return

            payload = bytes(self.buf[5:5 + length])
            crc_rx = struct.unpack("<I", bytes(self.buf[5 + length:total]))[0]
            crc_calc = zlib.crc32(bytes(self.buf[2:5 + length])) & 0xFFFFFFFF

            if crc_rx != crc_calc:
                # 从数据流中间接入时，第一帧必然是被拦腰截断的残帧：
                # 它出现在任何有效帧之前，不计入统计
                if self.frames > 0:
                    self.bad_crc += 1
                del self.buf[:1]
                continue

            self.frames += 1
            if ftype == TYPE_SAMPLE and length == 26:
                # 时间戳是单调 48 位微秒：低 32 位 + 高 16 位
                t_lo, t_hi, src, seq, _q0, v0, v1, v2, v3 = struct.unpack(
                    "<IHBHBiiii", payload)
                t_us = (t_hi << 32) | t_lo
                self.by_src[src] = self.by_src.get(src, 0) + 1
                if src in self.last_seq:
                    expect = (self.last_seq[src] + 1) & 0xFFFF
                    if seq != expect:
                        self.seq_gaps += 1
                self.last_seq[src] = seq
                # 单调展开（处理 32 位回绕）
                # 新值明显小于上次（差值超过半个计数范围）才算跨过一次回绕
                if (self._t_prev is not None and t_us < self._t_prev and
                        (self._t_prev - t_us) > (1 << 31)):
                    self._t_hi += 1 << 32
                self._t_prev = t_us
                t_mono = self._t_hi + t_us
                if self._t_first is None:
                    self._t_first = t_mono
                self._t_last = t_mono
                self.first_t = self._t_first
                self.last_t = self._t_last
                prev = self._src_t.get(src)
                if prev is not None:
                    d = t_us - prev
                    if 0 < d < 1000000:
                        self.deltas.setdefault(src, []).append(d)
                self._src_t[src] = t_us
                if len(self.samples) < 4096:
                    self.samples.append((src, t_us, v0, v1, v2, v3))
            elif ftype == TYPE_STATUS:
                self.status.append(payload.decode("utf-8", "replace"))

            del self.buf[:total]

    def snapshot(self):
        """返回当前统计的快照，便于"先冲刷再统计"。"""
        return {
            "frames": self.frames,
            "bad_crc": self.bad_crc,
            "bad_len": self.bad_len,
            "seq_gaps": self.seq_gaps,
            "by_src": dict(self.by_src),
        }

    def run(self, seconds):
        end = time.time() + seconds
        while time.time() < end:
            data = self.ser.read(4096)
            if data:
                self._feed(data)
                self.parse()
        # 收尾：再抽一次残留
        self._feed(self.ser.read(4096))
        self.parse()


def main():
    ap = argparse.ArgumentParser(description="datalogger 采集卡接收")
    ap.add_argument("--port", default="/dev/ttyACM0")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--seconds", type=float, default=10.0)
    ap.add_argument("--json", action="store_true", help="只输出 JSON 摘要")
    args = ap.parse_args()

    r = Reader(args.port, args.baud)
    try:
        r.run(args.seconds)
    finally:
        r.close()

    span = 0.0
    if r.first_t is not None and r.last_t is not None:
        span = (r.last_t - r.first_t) / 1e6

    summary = {
        "frames": r.frames,
        "bad_crc": r.bad_crc,
        "bad_len": r.bad_len,
        "seq_gaps": r.seq_gaps,
        "span_s": round(span, 3),
        "by_src": {SRC_NAMES.get(k, str(k)): v for k, v in sorted(r.by_src.items())},
        "rates_hz": {
            SRC_NAMES.get(k, str(k)): (round(v / span, 1) if span > 0 else 0.0)
            for k, v in sorted(r.by_src.items())
        },
        "status": r.status,
    }

    if args.json:
        print(json.dumps(summary, ensure_ascii=False))
        return 0 if (r.frames > 0 and r.bad_crc == 0 and r.seq_gaps == 0) else 1

    print("=" * 58)
    print(" 采集卡接收结果")
    print("=" * 58)
    print(f"  帧数            {r.frames}")
    print(f"  CRC 错误        {r.bad_crc}")
    print(f"  长度异常        {r.bad_len}")
    print(f"  序号断号        {r.seq_gaps}")
    print(f"  时间跨度        {span:.3f} s")
    for k, v in summary["by_src"].items():
        print(f"  {k:<14} {v} 帧（{v / span:.1f} Hz）" if span > 0 else f"  {k:<14} {v} 帧")
    for s in r.status:
        print(f"  状态帧: {s}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
