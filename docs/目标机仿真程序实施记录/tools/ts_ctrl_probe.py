#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""命令/状态探针（走查步骤 10、13 用）

上位机的「停止 / 复位」按钮走离散量，仿真程序收不到；本脚本直接发历史命令帧，
用来验证目标机的协议分支。

用法：
    python ts_ctrl_probe.py --cmd status              # 0x14 单次查询，打印状态
    python ts_ctrl_probe.py --cmd run                 # 0x01 运行（GO 放行）
    python ts_ctrl_probe.py --cmd stop                # 0x02 停止
    python ts_ctrl_probe.py --cmd reset               # 0x03 复位
    python ts_ctrl_probe.py --cmd reset-stop          # 0x04 停止并复位
    python ts_ctrl_probe.py --cmd wrongcpu            # 用错 CPU 号发 0x14，应无回复
    python ts_ctrl_probe.py --cmd badframe            # 发长度字段不符的帧，应无回复
    python ts_ctrl_probe.py --selftest                # 只验组帧/解析，不发网络

判据：
    · stop/reset/reset-stop/run 应收到 0x44AA 应答，负载 "OK"
    · status 应收到 29 B 负载，字段与界面一致
    · wrongcpu / badframe **不应**收到任何回复（收到即失败，说明路由守卫失效）
"""

import argparse
import socket
import struct
import sys
import time

HEAD_REQ = 0x33AA
HEAD_ACK = 0x44AA
TAIL = 0x55AA

CMD_RUN = 0x01
CMD_STOP = 0x02
CMD_RESET = 0x03
CMD_RESET_STOP = 0x04
CMD_STATUS = 0x14

STATE_NAMES = {0: "BOOT", 1: "READY", 2: "RUN", 3: "DEGRADED", 4: "SAFE_MODE", 5: "FAULT"}


def xor_checksum(payload):
    cs = 0
    for b in payload:
        cs ^= b
    return cs & 0xFFFF


def build_cmd(cmd, cpu, payload=b"", pkt_no=0, pkt_total=1, addr=0, head=HEAD_REQ, bad_len=False):
    total = 26 + len(payload)
    body = bytearray()
    body += struct.pack(">H", head)
    body += struct.pack(">I", total + (4 if bad_len else 0))   # 故意写错长度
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
    pkt_no, pkt_total, addr = struct.unpack(">III", data[8:20])
    payload = data[20:len(data) - 6]
    cs, tail = struct.unpack(">IH", data[len(data) - 6:])
    return dict(head=head, len=length, cmd=cmd, cpu=cpu, pkt_no=pkt_no,
                pkt_total=pkt_total, addr=addr, payload=payload, cs=cs, tail=tail)


def parse_status(payload):
    if len(payload) < 29:
        return None
    magic, ver, cpu, state, flags, go, bpu, bpl = struct.unpack(">HBBBBBBB", payload[:9])
    unreg, miss, boot, seq, cycle, drop, crc = struct.unpack(">HHIIIHH", payload[9:29])
    return dict(magic=magic, ver=ver, cpu=cpu, state=state, flags=flags, go=go,
                bp_used=bpu, bp_limit=bpl, unreg=unreg, miss=miss, boot=boot,
                seq=seq, cycle=cycle, drop=drop)


def selftest():
    ok = True

    def chk(name, cond, detail=""):
        nonlocal ok
        ok = ok and cond
        print("[%s] %s%s" % ("PASS" if cond else "FAIL", name,
                             ("  " + detail) if detail else ""))

    frame = build_cmd(CMD_STOP, 0)
    chk("停止帧 26 B", len(frame) == 26, str(len(frame)))
    p = parse_cmd(frame)
    chk("回读命令/CPU/长度", p and p["cmd"] == CMD_STOP and p["cpu"] == 0 and p["len"] == 26)
    chk("帧尾正确", p and p["tail"] == TAIL)
    chk("校验=0（空负载）", p and p["cs"] == 0)

    frame = build_cmd(CMD_STATUS, 3, payload=b"\x00")
    p = parse_cmd(frame)
    chk("状态帧 27 B 且 CPU=3", len(frame) == 27 and p["cpu"] == 3 and p["payload"] == b"\x00")
    chk("单字节负载校验=0", p["cs"] == 0)

    print("ts_ctrl_probe selftest: %s" % ("OK" if ok else "FAILED"))
    return 0 if ok else 1


def wait_ack(sock, want_cmd, cpu, timeout):
    sock.settimeout(timeout)
    end = time.time() + timeout
    while time.time() < end:
        try:
            data, _ = sock.recvfrom(2048)
        except socket.timeout:
            break
        p = parse_cmd(data)
        if p is None:
            continue
        if p["head"] == HEAD_ACK and p["cmd"] == want_cmd and p["cpu"] == cpu:
            return p
    return None


def main():
    ap = argparse.ArgumentParser(description="命令/状态探针（步骤 10/13）")
    ap.add_argument("--cmd", default="status",
                    choices=["status", "run", "stop", "reset", "reset-stop", "wrongcpu", "badframe"])
    ap.add_argument("--cpu", type=int, default=0)
    ap.add_argument("--group", default="225.0.1.7")
    ap.add_argument("--port", type=int, default=None)
    ap.add_argument("--timeout", type=float, default=1.0)
    ap.add_argument("--selftest", action="store_true")
    args = ap.parse_args()

    if args.selftest:
        return selftest()

    port = args.port if args.port else 20001 + args.cpu
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    try:
        mreq = struct.pack("4s4s", socket.inet_aton(args.group), socket.inet_aton("0.0.0.0"))
        sock.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP, mreq)
    except OSError as exc:
        print("加入组播失败：%s" % exc)
        return 2
    sock.bind(("", port))

    dest = (args.group, port)
    ok = True

    if args.cmd == "status":
        sock.sendto(build_cmd(CMD_STATUS, args.cpu, b"\x00"), dest)
        p = wait_ack(sock, CMD_STATUS, args.cpu, args.timeout)
        if not p:
            print("[FAIL] 没有收到 0x14 应答（CPU%d :%d）" % (args.cpu, port))
            ok = False
        else:
            st = parse_status(p["payload"])
            print("状态：state=%s flags=0x%02X go=%d bp=%d/%d unreg=0x%04X miss=0x%04X "
                  "boot=%d seq=%d cycle=%d drop=%d"
                  % (STATE_NAMES.get(st["state"], "?"), st["flags"], st["go"],
                     st["bp_used"], st["bp_limit"], st["unreg"], st["miss"],
                     st["boot"], st["seq"], st["cycle"], st["drop"]))
    elif args.cmd == "wrongcpu":
        wrong = (args.cpu + 1) & 0xFF
        sock.sendto(build_cmd(CMD_STATUS, wrong, b"\x00"), dest)
        p = wait_ack(sock, CMD_STATUS, wrong, args.timeout)
        if p:
            print("[FAIL] 错 CPU 号（%d）居然收到应答 —— 路由守卫失效" % wrong)
            ok = False
        else:
            print("[PASS] 错 CPU 号（%d）无应答（预期）" % wrong)
    elif args.cmd == "badframe":
        sock.sendto(build_cmd(CMD_STATUS, args.cpu, b"\x00", bad_len=True), dest)
        p = wait_ack(sock, CMD_STATUS, args.cpu, args.timeout)
        if p:
            print("[FAIL] 长度字段不符的帧被接受 —— 解析守卫失效")
            ok = False
        else:
            print("[PASS] 长度不符的帧被丢弃（无应答）")
    else:
        cmd_map = {"run": CMD_RUN, "stop": CMD_STOP,
                   "reset": CMD_RESET, "reset-stop": CMD_RESET_STOP}
        code = cmd_map[args.cmd]
        sock.sendto(build_cmd(code, args.cpu), dest)
        p = wait_ack(sock, code, args.cpu, args.timeout)
        if not p:
            print("[FAIL] 0x%02X 没有收到应答" % code)
            ok = False
        else:
            text = p["payload"].decode("ascii", "replace")
            print("[%s] 0x%02X 应答：%s" % ("PASS" if text == "OK" else "FAIL", code, text))
            ok = ok and (text == "OK")

    sock.close()
    print("ts_ctrl_probe：%s" % ("OK" if ok else "FAILED"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
