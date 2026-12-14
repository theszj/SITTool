#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""构型探针（TS13）：发 0x08，打印目标机回报的 ELFStructure 文本

上位机的一键构型要 6 台一起走、还要有 ELF 目录，定位单台问题时太重；
本脚本直接发 0x08，验证目标机的解析/比对/应答分支。

用法：
    python ts13_probe.py --names "FCC1CPU1.elf"                 # 正常（未配期望名单 → OK）
    python ts13_probe.py --names "a.elf,b.elf" --cpu 2 --port 20003
    python ts13_probe.py --names "BAD.elf" --expect-fail         # 期望目标机回 FAILED（配了期望名单时）
    python ts13_probe.py --bad-prefix                            # 前缀不对 → 应回 "ELFStructure:,FAILED"
    python ts13_probe.py --empty                                 # 空列表 → 应回 FAILED
    python ts13_probe.py --selftest                              # 只验组帧与判定，不发网络

判据（00 §7 TS13）：
    · 收到 0x44AA/0x08，负载以 "ELFStructure:" 开头；
    · 成功：负载含 ",OK"；失败：含 ",FAILED"（且不含 "OK"，否则上位机会误判成功）；
    · 前缀错/空列表 → 负载恰为 "ELFStructure:,FAILED"。
"""

import argparse
import socket
import struct
import sys
import time

HEAD_REQ = 0x33AA
HEAD_ACK = 0x44AA
TAIL = 0x55AA
CMD_STRUCTURE = 0x08

PREFIX = "ELFStructure:"


def xor_checksum(payload):
    cs = 0
    for b in payload:
        cs ^= b
    return cs & 0xFFFF


def build_cmd(cmd, cpu, payload=b"", pkt_no=0, pkt_total=1, addr=0, head=HEAD_REQ):
    total = 26 + len(payload)
    body = bytearray()
    body += struct.pack(">H", head)
    body += struct.pack(">I", total)
    body += struct.pack(">B", cmd & 0xFF)
    body += struct.pack(">B", cpu & 0xFF)
    body += struct.pack(">I", pkt_no)
    body += struct.pack(">I", pkt_total)
    body += struct.pack(">I", addr)
    body += payload
    body += struct.pack(">I", xor_checksum(payload))
    body += struct.pack(">H", TAIL)
    return bytes(body)


def parse_cmd(data):
    if len(data) < 26:
        return None
    head, length = struct.unpack(">HI", data[:6])
    cmd, cpu = data[6], data[7]
    payload = data[20:len(data) - 6]
    cs, tail = struct.unpack(">IH", data[len(data) - 6:])
    return dict(head=head, len=length, cmd=cmd, cpu=cpu,
                payload=payload, cs=cs, tail=tail)


def classify(payload_text):
    """返回 'ok' / 'failed' / 'unexpected'，与上位机判定口径一致（contains OK）。"""
    if not payload_text.startswith(PREFIX):
        return "unexpected"
    body = payload_text[len(PREFIX):]
    if "OK" in body:
        return "ok"
    if "FAILED" in body:
        return "failed"
    return "unexpected"


def selftest():
    ok = True

    def chk(name, cond, detail=""):
        nonlocal ok
        ok = ok and cond
        print("[%s] %s%s" % ("PASS" if cond else "FAIL", name,
                             ("  " + detail) if detail else ""))

    payload = (PREFIX + "a.elf,b.elf").encode("utf-8")
    frame = build_cmd(CMD_STRUCTURE, 0, payload)
    chk("帧长 = 26 + 负载", len(frame) == 26 + len(payload), str(len(frame)))
    p = parse_cmd(frame)
    chk("命令/CPU 正确", p and p["cmd"] == CMD_STRUCTURE and p["cpu"] == 0)
    chk("负载逐字节一致", p and p["payload"] == payload)
    chk("帧尾 0x55AA", p and p["tail"] == TAIL)
    chk("校验为负载异或", p and p["cs"] == xor_checksum(payload))

    chk("判定：成功", classify(PREFIX + "a.elf,OK") == "ok")
    chk("判定：失败", classify(PREFIX + "a.elf,FAILED") == "failed")
    chk("判定：前缀错", classify("BAD,FAILED") == "unexpected")
    chk("判定：失败文案里不能有 OK", classify(PREFIX + "OK.elf,FAILED") == "ok")

    print("ts13_probe selftest: %s" % ("OK" if ok else "FAILED"))
    return 0 if ok else 1


def main():
    ap = argparse.ArgumentParser(description="TS13 构型 0x08 探针")
    ap.add_argument("--names", default="", help="逗号分隔的 ELF 名（不含前缀）")
    ap.add_argument("--bad-prefix", action="store_true", help="发不含 ELFStructure: 的负载")
    ap.add_argument("--empty", action="store_true", help="发只有前缀的空列表")
    ap.add_argument("--cpu", type=int, default=0)
    ap.add_argument("--port", type=int, default=20001)
    ap.add_argument("--group", default="225.0.1.7")
    ap.add_argument("--timeout", type=float, default=1.5)
    ap.add_argument("--expect", choices=["ok", "failed"], default=None,
                    help="对结果做断言；不匹配则退出码 1")
    ap.add_argument("--selftest", action="store_true")
    args = ap.parse_args()

    if args.selftest:
        return selftest()

    if args.bad_prefix:
        text = "ELFStructureX:" + args.names
    elif args.empty:
        text = PREFIX
    else:
        text = PREFIX + args.names

    payload = text.encode("utf-8")
    frame = build_cmd(CMD_STRUCTURE, args.cpu, payload)

    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM, socket.IPPROTO_UDP)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    sock.bind(("", args.port))
    mreq = socket.inet_aton(args.group) + socket.inet_aton("0.0.0.0")
    sock.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP, mreq)
    sock.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_TTL, 1)
    sock.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_LOOP, 1)

    print("发送 0x08 → %s:%d，CPU%d，负载 %d B：%s"
          % (args.group, args.port, args.cpu, len(payload), text))
    sock.sendto(frame, (args.group, args.port))

    result = None
    end = time.time() + args.timeout
    sock.settimeout(args.timeout)
    while time.time() < end:
        try:
            data, _ = sock.recvfrom(4096)
        except socket.timeout:
            break
        p = parse_cmd(data)
        if not p or p["head"] != HEAD_ACK:
            continue
        if p["cmd"] != CMD_STRUCTURE or p["cpu"] != args.cpu:
            continue
        result = p
        break

    sock.close()

    if result is None:
        print("结果：超时，未收到 0x44AA/0x08 应答")
        return 1

    reply = result["payload"].decode("utf-8", "replace")
    verdict = classify(reply)
    print("应答：%s（%d B）" % (reply, len(result["payload"])))
    print("判定：%s" % {"ok": "成功", "failed": "失败", "unexpected": "格式不符"}[verdict])

    if args.expect is not None and verdict != args.expect:
        print("断言失败：期望 %s，实际 %s" % (args.expect, verdict))
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
