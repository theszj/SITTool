#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""TS06 判据探针：二次上电解析与运行时模型（两阶段）

阶段一（下发后、上电前）：
    python ts06_probe.py --phase before --seq 201
    断言：0x12 落盘成功；0x14 的 configSeq **仍是旧值**（落盘 ≠ 生效）；
          把（boot/active）写到 <nvm-dir>/.ts06_probe.txt 供阶段二比对。

阶段二（点「上电」按钮或重启程序后）：
    python ts06_probe.py --phase after --seq 201
    断言：configSeq = 201；flags.CONFIG_VALID 置位；state != SAFE_MODE；
          bpUsed <= bpLimit；bootSeq 比阶段一更大。

只读状态：
    python ts06_probe.py --phase status

注意：本探针不点界面按钮。阶段二的「上电」由用户点，或直接重启 UMSim_Convert.exe
（等价于真掉电，boot.seq 同样 +1）。
"""

import argparse
import os
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ts05_probe as t5  # noqa: E402

STATUS_MAGIC = 0x4453
STATUS_LEN = 29

FLAG_CONFIG_VALID = 0x01
FLAG_DEGRADED = 0x02
FLAG_SAFE_MODE = 0x04
FLAG_GO_ACTIVE = 0x40

STATE_NAMES = {0: "BOOT", 1: "READY", 2: "RUN", 3: "DEGRADED", 4: "SAFE_MODE", 5: "FAULT"}


def crc16(data):
    return t5.crc16(data)


def parse_status(payload):
    if len(payload) < STATUS_LEN:
        return None
    magic, ver, cpu, state, flags, go, bpu, bpl = struct.unpack(">HBBBBBBB", payload[:9])
    if magic != STATUS_MAGIC:
        return None
    unreg, miss, boot, cfg_seq, cycle, drop, crc = struct.unpack(">HHIIIHH", payload[9:29])
    if crc16(payload[:27]) != crc:
        return None
    return dict(ver=ver, cpu=cpu, state=state, flags=flags, go=go, bp_used=bpu,
                bp_limit=bpl, unreg=unreg, miss=miss, boot=boot, cfg_seq=cfg_seq,
                cycle=cycle, drop=drop)


def query_status(probe, cpu, timeout=1.0):
    frame = t5.build_frame(0x14, cpu, bytes([0]))
    probe.drain(0.08)
    probe.send(frame)
    deadline = time.time() + timeout
    while True:
        remain = deadline - time.time()
        if remain <= 0:
            return None
        probe.sock.settimeout(remain)
        try:
            data, _ = probe.sock.recvfrom(4096)
        except OSError:
            return None
        fr = t5.parse_frame(data)
        if fr is None or fr["head"] != t5.HEAD_ACK or fr["cmd"] != 0x14:
            continue
        st = parse_status(fr["payload"])
        if st is not None:
            return st


def show(tag, st):
    if st is None:
        print("  %s：无状态帧" % tag)
        return
    print("  %s：state=%s flags=0x%02X go=%d bp=%d/%d unreg=0x%04X boot=%d seq=%d cycle=%d"
          % (tag, STATE_NAMES.get(st["state"], "?"), st["flags"], st["go"],
             st["bp_used"], st["bp_limit"], st["unreg"], st["boot"], st["cfg_seq"],
             st["cycle"]))


def state_file(nvm_dir):
    return os.path.join(nvm_dir, ".ts06_probe.txt")


def save_state(nvm_dir, st, seq):
    try:
        with open(state_file(nvm_dir), "w", encoding="ascii") as f:
            f.write("boot=%d\nactive=%d\nseq=%d\n" % (st["boot"], st["cfg_seq"], seq))
    except OSError:
        pass


def load_state(nvm_dir):
    try:
        with open(state_file(nvm_dir), "r", encoding="ascii") as f:
            out = {}
            for line in f:
                if "=" in line:
                    k, v = line.strip().split("=", 1)
                    out[k] = int(v)
            return out
    except (OSError, ValueError):
        return None


def default_nvm_dir(cpu):
    here = os.path.dirname(os.path.abspath(__file__))
    root = os.path.abspath(os.path.join(here, "..", "..", ".."))
    return os.path.join(root, "x64", "Debug", "UMSim_Convert", "nvm", "cpu%d" % cpu)


def main():
    ap = argparse.ArgumentParser(description="TS06 判据探针（上电前后对比）")
    ap.add_argument("--phase", choices=["status", "before", "after"], default="status")
    ap.add_argument("--cpu", type=int, default=0)
    ap.add_argument("--seq", type=int, default=201, help="本次下发用的配置 seq")
    ap.add_argument("--group", default=t5.GROUP)
    ap.add_argument("--port", type=int, default=None)
    ap.add_argument("--nvm-dir", default=None)
    args = ap.parse_args()

    if args.cpu < 0 or args.cpu > 5:
        print("cpu 必须在 0..5")
        return 2

    port = args.port if args.port else t5.PORT_BASE + args.cpu
    nvm_dir = args.nvm_dir if args.nvm_dir else default_nvm_dir(args.cpu)

    probe = None
    try:
        probe = t5.Probe(args.group, port)
        print("目标：CPU%d  %s:%d" % (args.cpu, args.group, port))
        print("NVM 目录：%s" % nvm_dir)

        st0 = query_status(probe, args.cpu)
        show("当前", st0)
        if st0 is None:
            print("拿不到 0x14 状态帧：UMSim_Convert.exe 是否已启动？")
            return 3

        if args.phase == "status":
            return 0

        if args.phase == "before":
            ok_dl = True
            blob = t5.build_blob(seq=args.seq, sample_count=4)
            probe.drain()
            acks, commit = t5.send_download(probe, args.cpu, blob)
            if commit is None or commit["result"] != 0:
                print("[FAIL] 配置下发未成功：commit=%s" % (commit,))
                ok_dl = False
            else:
                print("[PASS] 配置已落盘（seq=%d，%d 片）" % (args.seq, t5.frag_count(blob)))

            st1 = query_status(probe, args.cpu)
            show("下发后", st1)
            if st1 is not None:
                if st1["cfg_seq"] == st0["cfg_seq"]:
                    print("[PASS] 未上电：configSeq 仍是旧值 %d（落盘 ≠ 生效）" % st1["cfg_seq"])
                else:
                    print("[FAIL] 未上电却已生效：configSeq %d -> %d"
                          % (st0["cfg_seq"], st1["cfg_seq"]))
                    ok_dl = False
                if st1["boot"] == st0["boot"]:
                    print("[PASS] 未上电：bootSeq 不变（%d）" % st1["boot"])
                else:
                    print("[FAIL] 未上电 bootSeq 变了：%d -> %d" % (st0["boot"], st1["boot"]))
                    ok_dl = False
                save_state(nvm_dir, st1, args.seq)

            print("\n下一步：点对应 CPU 卡的「上电」按钮（或重启 UMSim_Convert.exe），再跑")
            print("  python ts06_probe.py --phase after --seq %d --nvm-dir \"%s\""
                  % (args.seq, nvm_dir))
            return 0 if ok_dl else 1

        # after
        saved = load_state(nvm_dir) or {}
        st1 = st0
        ok = True
        if st1["cfg_seq"] == args.seq:
            print("[PASS] 上电后 configSeq = %d（本次下发）" % args.seq)
        else:
            print("[FAIL] 上电后 configSeq = %d，期望 %d" % (st1["cfg_seq"], args.seq))
            ok = False

        if st1["flags"] & FLAG_CONFIG_VALID:
            print("[PASS] flags.CONFIG_VALID 置位（0x%02X）" % st1["flags"])
        else:
            print("[FAIL] flags.CONFIG_VALID 未置位（0x%02X）" % st1["flags"])
            ok = False

        if st1["state"] != 4:
            print("[PASS] state=%s（不是 SAFE_MODE）" % STATE_NAMES.get(st1["state"], "?"))
        else:
            print("[FAIL] 仍处于 SAFE_MODE：A/B 无有效配置？")
            ok = False

        if st1["bp_limit"] > 0 and st1["bp_used"] <= st1["bp_limit"]:
            print("[PASS] 断点 %d/%d 合法" % (st1["bp_used"], st1["bp_limit"]))
        else:
            print("[FAIL] 断点计数非法：%d/%d" % (st1["bp_used"], st1["bp_limit"]))
            ok = False

        if saved and st1["boot"] > saved.get("boot", 0):
            print("[PASS] bootSeq %d -> %d（确实重新上电过）" % (saved["boot"], st1["boot"]))
        elif saved:
            print("[WARN] bootSeq 未增加（%d -> %d）：是否没点「上电」？"
                  % (saved["boot"], st1["boot"]))
        else:
            print("[INFO] 没有阶段一的记录，跳过 bootSeq 比较")

        if st1["unreg"] != 0:
            print("[INFO] 降级运行：unregMask=0x%04X（点地址不符或被 bpLimit 截断）"
                  % st1["unreg"])

        print("\nTS06 probe: %s" % ("OK" if ok else "FAILED"))
        return 0 if ok else 1
    except OSError as e:
        print("绑定 %s:%d 失败：%s（先关掉占用该端口的进程）" % (args.group, port, e))
        return 3
    finally:
        if probe is not None:
            probe.close()


if __name__ == "__main__":
    sys.exit(main())
