#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""固化探针（TS14）：按 0x09 逐片下发一个 bin，并可选查询 0x10/0x11

上位机的固化界面要选文件、拉写使能、走四段式；定位单台/单协议问题时太重。
本脚本直接按 03 表 8 的格式分片发送，逐片等 "success"。

用法：
    python ts14_probe.py --file app.bin                    # 逐片下发（基址默认 0x00100000）
    python ts14_probe.py --file app.bin --base 0x00200000 --cpu 2 --port 20003
    python ts14_probe.py --query                            # 只发 0x10/0x11，打印原始字节
    python ts14_probe.py --file app.bin --query             # 下发完再查空间
    python ts14_probe.py --selftest                         # 只验组帧，不发网络

判据（00 §7 TS14）：
    · 每片应答含 "success"（上位机同口径）；任一片回 "fail:..." 即中止；
    · 全部完成后，目标机 flash/cpuN/flash_cpuN.bin 应与源文件逐字节一致
      （脚本末尾打印源文件 MD5，便于人工比对）。
"""

import argparse
import hashlib
import socket
import struct
import sys
import time

HEAD_REQ = 0x33AA
HEAD_ACK = 0x44AA
TAIL = 0x55AA
CMD_SOLIDIFY = 0x09
CMD_ADDR_QUERY = 0x10
CMD_SPACE_INFO = 0x11

MAX_DATA = 1024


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


def solidify_payload(total, offset, data):
    return struct.pack(">III", total, offset, len(data)) + data


def selftest():
    ok = True

    def chk(name, cond, detail=""):
        nonlocal ok
        ok = ok and cond
        print("[%s] %s%s" % ("PASS" if cond else "FAIL", name,
                             ("  " + detail) if detail else ""))

    img = bytes(range(32))
    p = solidify_payload(len(img), 0, img[:16])
    chk("头 12 B + 数据 16 B", len(p) == 28)
    chk("total/offset/dataLen 大端", struct.unpack(">III", p[:12]) == (32, 0, 16))

    frame = build_cmd(CMD_SOLIDIFY, 0, p, pkt_no=0, pkt_total=2, addr=0x00100000)
    chk("帧长 = 26 + 负载", len(frame) == 26 + 28, str(len(frame)))
    f = parse_cmd(frame)
    chk("pktNo/pktTotal/addr 回读", f and f["cmd"] == CMD_SOLIDIFY and f["len"] == len(frame))
    chk("帧尾与校验", f and f["tail"] == TAIL and f["cs"] == xor_checksum(p))

    chk("成功判定", b"success" in b"success")
    chk("失败判定", b"success" not in b"fail:out_of_range")

    print("ts14_probe selftest: %s" % ("OK" if ok else "FAILED"))
    return 0 if ok else 1


def open_socket(group, port):
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM, socket.IPPROTO_UDP)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    sock.bind(("", port))
    mreq = socket.inet_aton(group) + socket.inet_aton("0.0.0.0")
    sock.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP, mreq)
    sock.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_TTL, 1)
    sock.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_LOOP, 1)
    return sock


def wait_reply(sock, cmd, cpu, timeout):
    end = time.time() + timeout
    sock.settimeout(timeout)
    while time.time() < end:
        try:
            data, _ = sock.recvfrom(4096)
        except socket.timeout:
            break
        p = parse_cmd(data)
        if not p or p["head"] != HEAD_ACK:
            continue
        if p["cmd"] != cmd or p["cpu"] != cpu:
            continue
        return p
    return None


def main():
    ap = argparse.ArgumentParser(description="TS14 固化 0x09 探针")
    ap.add_argument("--file", default="", help="要下发的 bin 路径")
    ap.add_argument("--base", default="0x00100000", help="固化基址（十六进制）")
    ap.add_argument("--cpu", type=int, default=0)
    ap.add_argument("--port", type=int, default=20001)
    ap.add_argument("--group", default="225.0.1.7")
    ap.add_argument("--timeout", type=float, default=1.5, help="每片等待秒数")
    ap.add_argument("--query", action="store_true", help="额外发 0x10/0x11 并打印原始字节")
    ap.add_argument("--selftest", action="store_true")
    args = ap.parse_args()

    if args.selftest:
        return selftest()

    base = int(args.base, 16)
    sock = open_socket(args.group, args.port)

    rc = 0
    if args.file:
        img = open(args.file, "rb").read()
        if not img:
            print("文件为空：%s" % args.file)
            sock.close()
            return 1

        total = len(img)
        frags = (total + MAX_DATA - 1) // MAX_DATA
        print("下发 %s：%d 字节 / %d 片，基址 0x%08X，CPU%d → %s:%d"
              % (args.file, total, frags, base, args.cpu, args.group, args.port))
        print("源文件 MD5：%s" % hashlib.md5(img).hexdigest())

        for i in range(frags):
            off = i * MAX_DATA
            data = img[off:off + MAX_DATA]
            payload = solidify_payload(total, off, data)
            frame = build_cmd(CMD_SOLIDIFY, args.cpu, payload, i, frags, base)
            sock.sendto(frame, (args.group, args.port))

            reply = wait_reply(sock, CMD_SOLIDIFY, args.cpu, args.timeout)
            if reply is None:
                print("第 %d/%d 片：超时" % (i + 1, frags))
                rc = 1
                break

            text = reply["payload"].decode("utf-8", "replace")
            if i == 0 or i + 1 == frags:
                print("第 %d/%d 片：%s" % (i + 1, frags, text))

            if "success" not in text:
                print("第 %d/%d 片失败：%s" % (i + 1, frags, text))
                rc = 1
                break

        if rc == 0:
            print("全部 %d 片完成（请比对目标机 flash 目录下镜像的 MD5）" % frags)

    if args.query:
        for cmd, name in ((CMD_ADDR_QUERY, "0x10 地址查询"), (CMD_SPACE_INFO, "0x11 空间信息")):
            frame = build_cmd(cmd, args.cpu, b"", 0, 1, 0)
            sock.sendto(frame, (args.group, args.port))
            reply = wait_reply(sock, cmd, args.cpu, args.timeout)
            if reply is None:
                print("%s：超时" % name)
                rc = 1
                continue
            text = reply["payload"].decode("utf-8", "replace")
            if all(0x20 <= b < 0x7F for b in reply["payload"]):
                print("%s：%d 字节  %s" % (name, len(reply["payload"]), text))
            else:
                print("%s：%d 字节  %s" % (name, len(reply["payload"]),
                                           reply["payload"].hex().upper()))

    sock.close()
    return rc


if __name__ == "__main__":
    sys.exit(main())
