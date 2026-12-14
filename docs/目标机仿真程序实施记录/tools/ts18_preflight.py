#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""TS18 预检：6 台目标机在线 + 0x14 状态帧自检

用途：
    · 联调开始前确认 6 个实例都起来了、端口对、状态帧能解析；
    · 不代替上位机，只做“链路与实例存活”的快速判断。

用法（先启动目标机仿真程序）：
    python ts18_preflight.py --status-all
    python ts18_preflight.py --selftest

返回码：0 = 全部在线 / 自检通过；1 = 有实例无应答或自检失败。
"""

import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ts15_probe as t15  # noqa: E402


def selftest():
    ok = True

    def chk(name, cond, detail=""):
        nonlocal ok
        ok = ok and cond
        print("[%s] %s%s" % ("PASS" if cond else "FAIL", name,
                             ("  " + detail) if detail else ""))

    f = t15.build_cmd(t15.CMD_STATUS, 0, b"\x00")
    chk("0x14 查询帧长 = 26 + 1 B mode", len(f) == 27, str(len(f)))
    p = t15.parse_cmd(f)
    chk("cmd/cpu/帧尾", p and p["cmd"] == 0x14 and p["cpu"] == 0 and p["tail"] == 0x55AA)

    st = bytearray(29)
    struct.pack_into(">H", st, 0, 0x4453)
    st[2] = 1
    st[3] = 2
    st[4] = 2
    st[5] = 0x41
    struct.pack_into(">I", st, 21, 1234)
    d = t15.parse_status(bytes(st))
    chk("29 B 状态帧解析", d and d["cpu"] == 2 and d["state"] == 2 and d["cycle"] == 1234)
    chk("GO_ACTIVE 位", d and (d["flags"] & 0x40) != 0)

    print("ts18_preflight selftest: %s" % ("OK" if ok else "FAILED"))
    return 0 if ok else 1


def main():
    ap = argparse.ArgumentParser(description="TS18 预检：6 台在线")
    ap.add_argument("--status-all", action="store_true")
    ap.add_argument("--group", default="225.0.1.7")
    ap.add_argument("--timeout", type=float, default=1.5)
    ap.add_argument("--selftest", action="store_true")
    args = ap.parse_args()

    if args.selftest:
        return selftest()

    if not args.status_all:
        ap.print_help()
        return 0

    online = 0
    for cpu in range(6):
        port = 20001 + cpu
        status = None
        try:
            sock = t15.open_socket(args.group, port)
            status = t15.query_status(sock, args.group, port, cpu, args.timeout)
            sock.close()
        except OSError as e:
            print("CPU%d :%d  绑定/收包失败：%s" % (cpu, port, e))
            continue

        if status is not None:
            print("CPU%d :%d  %s" % (cpu, port, t15.fmt_status(status)))
            online += 1
        else:
            print("CPU%d :%d  无应答（确认实例已启动、端口未被其他程序占用）" % (cpu, port))

    print("在线 %d/6" % online)
    return 0 if online == 6 else 1


if __name__ == "__main__":
    sys.exit(main())
