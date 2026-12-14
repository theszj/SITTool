#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""TS11 判据探针：回传组帧（TxFrame）

用途：在真 UDP 上收目标机发来的 64 B 回传帧，验证"组号轮转 / 包号连续 /
校验和 / flags / 槽位"与离线单测结论一致。

联调步骤（需要 UMSim_Convert 已启动并完成两次上电）：
    1) 启动 UMSim_Convert.exe（6 个实例自动上电）
    2) 用上位机下发 DebugConfig-TS-CPU0.xml，然后重启程序（= 下电重上电）
    3) python ts11_probe.py --port 20001 --seconds 10

判据对照：
    · frames > 0，且组号按 0..N-1 循环（N = 最大组号 + 1）
    · pkt_seq 逐帧 +1（允许 65535→0 回绕），缺口数应为 0
    · 坏帧数（头/长度/校验）应为 0
    · flags.bit7 == activeSeq 最低位（用 --expect-lsb 指定，未知则只打印）
    · flags.bit0 = 0（本程序的采样是同步的，正常不应出现 INCOMPLETE）

自检（不需要网络，验证解码器本身）：
    python ts11_probe.py --selftest
"""

import argparse
import socket
import struct
import sys
import time

TX_HEAD = 0xFFFF
TX_INCOMPLETE = 0x01
TX_DEGRADED = 0x02
TX_SEQ_LSB = 0x80
FIXED = 8          # 头 6 + 校验 2


def be16(b, off):
    return (b[off] << 8) | b[off + 1]


def be32(b, off):
    return (b[off] << 24) | (b[off + 1] << 16) | (b[off + 2] << 8) | b[off + 3]


def decode_tx_frame(data):
    """返回 dict 或 (None, 原因)。"""
    if len(data) < FIXED:
        return None, "too_short(%d)" % len(data)
    if be16(data, 0) != TX_HEAD:
        return None, "bad_head(0x%04X)" % be16(data, 0)

    payload_len = len(data) - FIXED
    if payload_len % 4 != 0:
        return None, "payload_not_word_aligned(%d)" % payload_len

    calc = 0
    for i in range(payload_len):
        calc ^= data[6 + i]
    got = be16(data, len(data) - 2)
    if calc != got:
        return None, "bad_checksum(0x%04X!=0x%04X)" % (got, calc)

    slots = [be32(data, 6 + 4 * i) for i in range(payload_len // 4)]
    return {
        "pkt_seq": be16(data, 2),
        "group": data[4],
        "flags": data[5],
        "slots": slots,
        "len": len(data),
    }, None


def build_tx_frame(pkt_seq, group, flags, slots):
    payload = bytearray()
    for v in slots:
        payload += struct.pack(">I", v & 0xFFFFFFFF)
    cs = 0
    for b in payload:          # 校验只覆盖负载（与目标机 buildTxFrame 同口径）
        cs ^= b
    head = struct.pack(">HBB", pkt_seq, group, flags)
    return struct.pack(">H", TX_HEAD) + head + bytes(payload) + struct.pack(">H", cs)


def selftest():
    slots = [0x1000 + i for i in range(14)]
    frame = build_tx_frame(5, 0, TX_SEQ_LSB, slots)
    ok = True

    def chk(name, cond, detail=""):
        nonlocal ok
        ok = ok and cond
        print("[%s] %s%s" % ("PASS" if cond else "FAIL", name,
                             ("  " + detail) if detail else ""))

    chk("长度 64 B", len(frame) == 64, str(len(frame)))
    d, err = decode_tx_frame(frame)
    chk("解码成功", d is not None, str(err))
    if d:
        chk("包号/组号/flags", d["pkt_seq"] == 5 and d["group"] == 0 and d["flags"] == 0x80)
        chk("14 个槽", len(d["slots"]) == 14, str(len(d["slots"])))
        chk("槽值一致", d["slots"] == slots)

    bad = bytearray(frame)
    bad[6] ^= 0xFF
    d2, err2 = decode_tx_frame(bytes(bad))
    chk("改负载后校验失败", d2 is None and err2.startswith("bad_checksum"), str(err2))

    short, err3 = decode_tx_frame(frame[:6])
    chk("短帧被拒", short is None and err3.startswith("too_short"), str(err3))

    print("TS11 probe selftest: %s" % ("OK" if ok else "FAILED"))
    return 0 if ok else 1


def listen(group, port, seconds, expect_lsb, want_dump):
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    try:
        sock.bind(("", port))
    except OSError as exc:
        print("bind %d 失败：%s（端口可能被上位机独占）" % (port, exc))
        return 2

    try:
        mreq = struct.pack("4s4s", socket.inet_aton(group), socket.inet_aton("0.0.0.0"))
        sock.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP, mreq)
    except OSError as exc:
        print("加入组播 %s 失败：%s" % (group, exc))
        sock.close()
        return 2

    sock.settimeout(0.5)
    deadline = time.time() + seconds
    frames, bad, acks = [], 0, 0
    reasons = {}

    print("监听 %s:%d，%d 秒（Ctrl+C 提前结束）…" % (group, port, seconds))
    while time.time() < deadline:
        try:
            data, _addr = sock.recvfrom(2048)
        except socket.timeout:
            continue
        except KeyboardInterrupt:
            break
        # 0x44AA 是命令应答（0x14 查询/0x01 等的回执），与本探针无关，
        # 但与回传帧共用同一组播端口，会一起收到 —— 单独计数，不算坏帧
        if len(data) >= 2 and be16(data, 0) == 0x44AA:
            acks += 1
            continue

        d, err = decode_tx_frame(data)
        if d is None:
            bad += 1
            reasons[err] = reasons.get(err, 0) + 1
            continue
        frames.append(d)

    sock.close()

    print("\n=== 结果 ===")
    print("帧数 %d，坏帧 %d，应答帧（0x44AA，已忽略）%d" % (len(frames), bad, acks))
    for k, v in sorted(reasons.items()):
        print("  坏帧原因 %s × %d" % (k, v))

    if not frames:
        print("没有收到回传帧：确认程序已启动、配置已生效（两次上电）、GO 已放行")
        return 1

    groups = [f["group"] for f in frames]
    gcount = max(groups) + 1
    rot_bad = sum(1 for f in frames if f["group"] != (f["pkt_seq"] % gcount))
    print("组数（推测）%d，组号轮转不符 %d 帧" % (gcount, rot_bad))

    gaps = 0
    for a, b in zip(frames, frames[1:]):
        if (b["pkt_seq"] - a["pkt_seq"]) & 0xFFFF != 1:
            gaps += 1
    print("包号缺口 %d 处" % gaps)

    inc = sum(1 for f in frames if f["flags"] & TX_INCOMPLETE)
    deg = sum(1 for f in frames if f["flags"] & TX_DEGRADED)
    lsb0 = sum(1 for f in frames if f["flags"] & TX_SEQ_LSB)
    print("flags：INCOMPLETE %d 帧，DEGRADED %d 帧，bit7=1 的 %d 帧" % (inc, deg, lsb0))

    if expect_lsb is not None:
        got = 1 if lsb0 == len(frames) else (0 if lsb0 == 0 else -1)
        print("bit7 期望 %d，实测 %s" % (expect_lsb, "混合" if got < 0 else got))

    if want_dump:
        f = frames[-1]
        print("\n最后一帧：seq=%d group=%d flags=0x%02X len=%d"
              % (f["pkt_seq"], f["group"], f["flags"], f["len"]))
        print("槽值：" + " ".join("%08X" % v for v in f["slots"]))

    ok = (bad == 0) and (rot_bad == 0) and (gaps == 0) and (inc == 0)
    if expect_lsb is not None:
        ok = ok and (lsb0 == (len(frames) if expect_lsb else 0))
    print("\nTS11 探针：%s" % ("OK" if ok else "FAILED"))
    return 0 if ok else 1


def main():
    ap = argparse.ArgumentParser(description="TS11 回传帧探针")
    ap.add_argument("--group", default="225.0.1.7")
    ap.add_argument("--port", type=int, default=20001)
    ap.add_argument("--seconds", type=float, default=10.0)
    ap.add_argument("--expect-lsb", type=int, choices=[0, 1], default=None)
    ap.add_argument("--dump", action="store_true", help="打印最后一帧的槽值")
    ap.add_argument("--selftest", action="store_true", help="只跑解码器自检，不开网络")
    args = ap.parse_args()

    if args.selftest:
        return selftest()
    return listen(args.group, args.port, args.seconds, args.expect_lsb, args.dump)


if __name__ == "__main__":
    sys.exit(main())
