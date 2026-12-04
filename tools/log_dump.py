#!/usr/bin/env python3
"""把板载 W25Q64 上的日志导出来。

板子是单向发送的，所以流程是：
  1. PC 先打开串口（USB CDC 无流控，先开再发命令才不会漏字节）
  2. 发一个 'D' 触发固件导出
  3. 收 BLOCK 帧（每片 512 字节）拼回 4 KB 块
  4. 逐块校验：块内是一串 A5 5A 帧，逐帧验 CRC

用法：
    python3 tools/log_dump.py                    # 导出到 /tmp/spark1_log.bin
    python3 tools/log_dump.py --out log.bin --seconds 30
"""

import argparse
import re
import struct
import sys
import time
import zlib

TYPE_SAMPLE = 0x01
TYPE_STATUS = 0x02
TYPE_BLOCK = 0x10
SYNC = b"\xa5\x5a"


def parse_frames(blob):
    """从一块数据里切出所有 A5 5A 帧，返回 (帧列表, 坏帧数, 长度异常数)。"""
    frames, bad, bad_len = [], 0, 0
    i = 0
    while True:
        j = blob.find(SYNC, i)
        if j < 0:
            break
        if j + 5 > len(blob):
            break
        ftype = blob[j + 2]
        length = blob[j + 3] | (blob[j + 4] << 8)
        if length > 512 or j + 5 + length + 4 > len(blob):
            bad_len += 1
            i = j + 1
            continue
        payload = blob[j + 5:j + 5 + length]
        crc_rx = struct.unpack("<I", blob[j + 5 + length:j + 9 + length])[0]
        crc_calc = zlib.crc32(blob[j + 2:j + 5 + length]) & 0xFFFFFFFF
        if crc_rx != crc_calc:
            bad += 1
        else:
            frames.append((ftype, payload))
        i = j + 9 + length
    return frames, bad, bad_len


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default="/dev/ttyACM0")
    ap.add_argument("--out", default="/tmp/spark1_log.bin")
    ap.add_argument("--seconds", type=float, default=20.0)
    ap.add_argument("--blocks", type=int, default=0,
                    help="期望导出多少块（0 = 收到没有新块为止）")
    args = ap.parse_args()

    import serial
    ser = serial.Serial(args.port, 115200, timeout=0.5)
    time.sleep(0.2)
    ser.reset_input_buffer()
    ser.write(b"D")
    ser.flush()

    buf = bytearray()
    chunks = {}          # (block, offset) -> bytes
    end = time.time() + args.seconds
    idle_since = None
    while time.time() < end:
        data = ser.read(4096)
        if data:
            buf.extend(data)
            idle_since = None
        else:
            if idle_since is None:
                idle_since = time.time()
            elif time.time() - idle_since > 2.0:
                break                   # 2 秒没有新数据：认为导出结束

        # 从缓冲区里切帧
        while True:
            i = buf.find(SYNC)
            if i < 0:
                if len(buf) > 1:
                    del buf[:-1]
                break
            if i > 0:
                del buf[:i]
            if len(buf) < 5:
                break
            length = buf[3] | (buf[4] << 8)
            total = 5 + length + 4
            if len(buf) < total:
                break
            ftype = buf[2]
            payload = bytes(buf[5:5 + length])
            crc_rx = struct.unpack("<I", bytes(buf[5 + length:total]))[0]
            crc_calc = zlib.crc32(bytes(buf[2:5 + length])) & 0xFFFFFFFF
            del buf[:total]
            if crc_rx != crc_calc:
                continue
            if ftype == TYPE_BLOCK and length >= 6:
                blk, off, n = struct.unpack("<HHH", payload[:6])
                chunks[(blk, off)] = payload[6:6 + n]
    ser.close()

    # 按块号 + 偏移顺序拼回完整块
    blocks = {}
    for (blk, off), data in sorted(chunks.items()):
        cur = blocks.setdefault(blk, bytearray())
        if len(cur) < off:              # 理论上不会缺片；缺了补零让长度对上
            cur.extend(b"\x00" * (off - len(cur)))
        cur.extend(data)

    total_bytes = 0
    total_frames = 0
    bad_crc = 0
    bad_len = 0
    with open(args.out, "wb") as f:
        for blk in sorted(blocks):
            blob = bytes(blocks[blk])
            total_bytes += len(blob)
            frames, bad, blen = parse_frames(blob)
            total_frames += len(frames)
            bad_crc += bad
            bad_len += blen
            f.write(blob)

    print("=" * 60)
    print(" 板载 Flash 日志导出")
    print("=" * 60)
    print(f"  块数        {len(blocks)}")
    print(f"  数据字节    {total_bytes}")
    print(f"  有效帧      {total_frames}")
    print(f"  坏 CRC 帧   {bad_crc}")
    print(f"  长度异常    {bad_len}")
    print(f"  输出文件    {args.out}")
    ok = (len(blocks) > 0 and total_frames > 0 and bad_crc == 0)
    print("\n==> " + ("日志完整 ✅" if ok else "日志有问题 ❌"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
