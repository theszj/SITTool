#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""停止/复位/运行探针（TS15）：0x01/0x02/0x03/0x04 + 0x14 状态回读

虚拟 DI 只能在目标机界面点（15c，走的是同一条内部入口）；本脚本先验协议侧：
    · 0x02 未 GO 时回 OK，但不停周期（"无副作用"）
    · 0x01 放行后 0x03 复位：cycle 归零、GO 保持
    · 0x02 停止：GO 撤、state=READY、cycle 冻结
    · 0x04：复位 + 停止

用法：
    python ts15_probe.py --status                  # 查一次状态
    python ts15_probe.py --sequence                # 依次跑 0x02(未GO)/0x01/0x03/0x02/0x04
    python ts15_probe.py --cmd run --cmd status    # 按顺序发单条命令
    python ts15_probe.py --selftest                # 只验组帧/解析，不发网络

口径：00 §7 TS15 / TS15-停止复位运行与虚拟DI.md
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

STATUS_MAGIC = 0x4453
STATUS_LEN = 29

STATE_NAMES = {0: "BOOT", 1: "READY", 2: "RUN", 3: "DEGRADED", 4: "SAFE_MODE", 5: "FAULT"}
FLAG_NAMES = [(0x01, "CONFIG_VALID"), (0x02, "DEGRADED"), (0x04, "SAFE_MODE"),
              (0x08, "NVM_ERR"), (0x10, "PRE_ERR"), (0x20, "HOOK_ERR"), (0x40, "GO_ACTIVE")]

CMD_NAMES = {CMD_RUN: "0x01 运行", CMD_STOP: "0x02 停止", CMD_RESET: "0x03 复位",
             CMD_RESET_STOP: "0x04 停止并复位"}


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
    return dict(head=head, len=length, cmd=cmd, cpu=cpu, payload=payload, cs=cs, tail=tail)


def parse_status(payload):
    if len(payload) != STATUS_LEN:
        return None
    magic, = struct.unpack(">H", payload[:2])
    if magic != STATUS_MAGIC:
        return None
    return dict(ver=payload[2], cpu=payload[3], state=payload[4], flags=payload[5],
                go_state=payload[6], bp_used=payload[7], bp_limit=payload[8],
                unreg=struct.unpack(">H", payload[9:11])[0],
                miss=struct.unpack(">H", payload[11:13])[0],
                boot=struct.unpack(">I", payload[13:17])[0],
                cfg=struct.unpack(">I", payload[17:21])[0],
                cycle=struct.unpack(">I", payload[21:25])[0],
                txdrop=struct.unpack(">H", payload[25:27])[0])


def fmt_status(s):
    if not s:
        return "（无法解析）"
    flags = "|".join(n for bit, n in FLAG_NAMES if s["flags"] & bit) or "0"
    return ("state=%s(0x%02X) flags=0x%02X[%s] go_state=%d boot=%d cfg=%d cycle=%d unreg=0x%04X"
            % (STATE_NAMES.get(s["state"], "?"), s["state"], s["flags"], flags,
               s["go_state"], s["boot"], s["cfg"], s["cycle"], s["unreg"]))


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


def send_cmd(sock, group, port, cmd, cpu, timeout):
    """发一条空负载命令，等同命令字的应答；返回 (reply, text)。"""
    sock.sendto(build_cmd(cmd, cpu), (group, port))
    reply = wait_reply(sock, cmd, cpu, timeout)
    if reply is None:
        return None, ""
    text = reply["payload"].decode("utf-8", "replace")
    return reply, text


def query_status(sock, group, port, cpu, timeout):
    sock.sendto(build_cmd(CMD_STATUS, cpu, b"\x00"), (group, port))
    reply = wait_reply(sock, CMD_STATUS, cpu, timeout)
    if reply is None:
        return None
    return parse_status(reply["payload"])


def selftest():
    ok = True

    def chk(name, cond, detail=""):
        nonlocal ok
        ok = ok and cond
        print("[%s] %s%s" % ("PASS" if cond else "FAIL", name, ("  " + detail) if detail else ""))

    f = build_cmd(CMD_RUN, 2)
    chk("0x01 帧长 = 26", len(f) == 26, str(len(f)))
    p = parse_cmd(f)
    chk("cmd/cpu/帧尾/校验", p and p["cmd"] == 1 and p["cpu"] == 2
        and p["tail"] == TAIL and p["cs"] == 0)

    st = bytearray(STATUS_LEN)
    struct.pack_into(">H", st, 0, STATUS_MAGIC)
    st[2] = 1
    st[3] = 5
    st[4] = 2
    st[5] = 0x41
    st[6] = 1
    struct.pack_into(">I", st, 21, 12345)
    d = parse_status(bytes(st))
    chk("0x14 29 B 解析", d and d["cpu"] == 5 and d["state"] == 2 and d["cycle"] == 12345)
    chk("state 名字", STATE_NAMES.get(d["state"]) == "RUN")
    chk("GO_ACTIVE 位", (d["flags"] & 0x40) != 0)

    chk("短帧拒绝", parse_status(bytes(st[:20])) is None)
    print("ts15_probe selftest: %s" % ("OK" if ok else "FAILED"))
    return 0 if ok else 1


def print_status(tag, s):
    print("%-22s %s" % (tag, fmt_status(s)))


def run_sequence(sock, group, port, cpu, timeout, pause):
    rc = 0

    def chk(name, cond, detail=""):
        nonlocal rc
        if not cond:
            rc = 1
        print("[%s] %s%s" % ("PASS" if cond else "FAIL", name, ("  " + detail) if detail else ""))

    s0 = query_status(sock, group, port, cpu, timeout)
    print_status("基线", s0)
    if s0 is None:
        print("没有 0x14 应答：确认目标机已启动、CPU/端口匹配")
        return 1

    # 只有基线真的"未 GO"时，0x02 才应无副作用。
    # 基线已 GO（auto 模式，或之前发过 0x01）时，这条 0x02 本来就要停周期。
    baseline_go = (s0["flags"] & 0x40) != 0

    reply, text = send_cmd(sock, group, port, CMD_STOP, cpu, timeout)
    chk("0x02（首条）有回执", reply is not None, text)
    time.sleep(pause)
    s1 = query_status(sock, group, port, cpu, timeout)
    print_status("0x02 之后", s1)
    if baseline_go:
        print("[SKIP] 未 GO 的 0x02 未停周期：基线已 GO（auto 模式或之前发过 0x01）；"
              "要测该分支请在 manual 模式下重新上电后再跑")
    elif s0["state"] not in (4, 5) and s1 is not None:
        chk("未 GO 的 0x02 未停周期", s1["cycle"] > s0["cycle"],
            "cycle %d → %d" % (s0["cycle"], s1["cycle"]))

    reply, text = send_cmd(sock, group, port, CMD_RUN, cpu, timeout)
    chk("0x01 有回执", reply is not None, text)
    time.sleep(pause)
    s2 = query_status(sock, group, port, cpu, timeout)
    print_status("0x01 之后", s2)
    if s2 is not None and s2["state"] not in (4, 5):
        chk("0x01 后 GO_ACTIVE 置位", (s2["flags"] & 0x40) != 0, "flags=0x%02X" % s2["flags"])

    time.sleep(pause)
    reply, text = send_cmd(sock, group, port, CMD_RESET, cpu, timeout)
    chk("0x03 有回执", reply is not None, text)
    s3 = query_status(sock, group, port, cpu, timeout)
    print_status("0x03 之后", s3)
    if s3 is not None:
        chk("0x03 后 cycle 归零附近", s3["cycle"] < max(10, s2["cycle"] // 2 if s2 else 10),
            "cycle=%d" % s3["cycle"])
        if s2 is not None:
            chk("0x03 后 GO 保持", (s3["flags"] & 0x40) == (s2["flags"] & 0x40),
                "flags 0x%02X → 0x%02X" % (s2["flags"], s3["flags"]))

    reply, text = send_cmd(sock, group, port, CMD_STOP, cpu, timeout)
    chk("0x02（GO 后）有回执", reply is not None, text)
    pause_ms = max(1, int(pause * 1000))
    time.sleep(pause)
    s4 = query_status(sock, group, port, cpu, timeout)
    time.sleep(pause)
    s5 = query_status(sock, group, port, cpu, timeout)
    print_status("0x02 之后", s4)
    print_status("再过 %d ms" % pause_ms, s5)
    if s4 is not None:
        chk("0x02 后 GO 撤除", (s4["flags"] & 0x40) == 0, "flags=0x%02X" % s4["flags"])
        if s4["state"] not in (4, 5):
            chk("0x02 后 state=READY", s4["state"] == 1, STATE_NAMES.get(s4["state"], "?"))
    if s4 is not None and s5 is not None:
        if s4["state"] in (4, 5):
            print("[SKIP] 0x02 后 cycle 冻结：目标机未加载配置（state=%s），0x02 按设计无副作用"
                  % STATE_NAMES.get(s4["state"], "?"))
        else:
            chk("0x02 后 cycle 冻结", s4["cycle"] == s5["cycle"],
                "%d vs %d" % (s4["cycle"], s5["cycle"]))

    reply, text = send_cmd(sock, group, port, CMD_RESET_STOP, cpu, timeout)
    chk("0x04 有回执", reply is not None, text)
    s6 = query_status(sock, group, port, cpu, timeout)
    print_status("0x04 之后", s6)
    if s6 is not None:
        chk("0x04 后 cycle=0", s6["cycle"] == 0, "cycle=%d" % s6["cycle"])
        chk("0x04 后 GO 撤除", (s6["flags"] & 0x40) == 0, "flags=0x%02X" % s6["flags"])

    return rc


def main():
    ap = argparse.ArgumentParser(description="TS15 停止/复位/运行探针")
    ap.add_argument("--cpu", type=int, default=0)
    ap.add_argument("--port", type=int, default=20001)
    ap.add_argument("--group", default="225.0.1.7")
    ap.add_argument("--timeout", type=float, default=1.5, help="每条命令等待秒数")
    ap.add_argument("--pause", type=float, default=0.2, help="命令之间的观察间隔")
    ap.add_argument("--status", action="store_true", help="只查一次 0x14")
    ap.add_argument("--sequence", action="store_true", help="跑完整顺序")
    ap.add_argument("--cmd", action="append", default=[],
                    choices=["run", "stop", "reset", "reset_stop"],
                    help="按顺序发单条命令（可重复）")
    ap.add_argument("--selftest", action="store_true")
    args = ap.parse_args()

    if args.selftest:
        return selftest()

    sock = open_socket(args.group, args.port)
    rc = 0
    try:
        if args.status:
            print_status("状态", query_status(sock, args.group, args.port, args.cpu, args.timeout))

        for name in args.cmd:
            cmd = {"run": CMD_RUN, "stop": CMD_STOP,
                   "reset": CMD_RESET, "reset_stop": CMD_RESET_STOP}[name]
            reply, text = send_cmd(sock, args.group, args.port, cmd, args.cpu, args.timeout)
            if reply is None:
                print("%s：超时" % CMD_NAMES[cmd])
                rc = 1
                continue
            print("%s：%s" % (CMD_NAMES[cmd], text if text else "(无负载)"))
            time.sleep(args.pause)
            print_status("  之后", query_status(sock, args.group, args.port, args.cpu, args.timeout))

        if args.sequence:
            rc = run_sequence(sock, args.group, args.port, args.cpu, args.timeout, args.pause) or rc
    finally:
        sock.close()
    return rc


if __name__ == "__main__":
    sys.exit(main())
