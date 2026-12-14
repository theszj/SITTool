#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""TS04 判据探针：伪上位机 <-> 目标机仿真程序（单实例命令路由）

用法（先启动 UMSim_Convert.exe，6 个实例默认随窗口启动）：
    python ts04_probe.py                # 测 CPU0（225.0.1.7:20001）
    python ts04_probe.py --cpu 3        # 测 CPU3
    python ts04_probe.py --repeat 3     # 连测 3 轮

判定项（与 00 号文 §7 TS04 判据一一对应）：
  T1  0x14 mode=0         -> 55 B 应答，magic/ver/cpu/CRC 正确
  T2  0x14 空负载         -> 55 B 应答（空负载等价 mode=0）
  T3  0x01                -> 负载 "OK"，且回显 pktNo/pktTotal/addr
  T4  0x02 / 0x03 / 0x04  -> 负载 "OK"
  T5  0x05                -> 负载 "UNSUPPORTED"（已停用命令，不静默）
  T6  0x08                -> 负载 "UNSUPPORTED"（TS13 才接入）
  T7  错 CPU 号 0x14      -> 0.6 s 内无任何应答
  T8  坏校验 0x14         -> 0.6 s 内无任何应答（parseErrors 计数）
  T9  帧头 0x44AA         -> 0.6 s 内无应答（自身应答回环不应被二次回复）
  T10 0x14 mode=1/2       -> 立即回一帧 + 每秒一帧；停后不再有周期帧

注意：本脚本只验证「协议与动作」。断点语义、回调耗时、实时性、离散量板卡通路、
NVM 寿命与真实网络抖动不在覆盖范围内（见 00 号文 §9）。
"""

import argparse
import socket
import struct
import sys
import time

GROUP = "225.0.1.7"
PORT_BASE = 20001

HEAD_REQ = 0x33AA
HEAD_ACK = 0x44AA
TAIL = 0x55AA

CMD_RUN = 0x01
CMD_STOP = 0x02
CMD_RESET = 0x03
CMD_RESET_AND_STOP = 0x04
CMD_READ_DATA = 0x05
CMD_STRUCTURE = 0x08
CMD_DEBUG_STATUS = 0x14

DBG_MAGIC = 0x4453
DBG_VER = 1
DBG_LEN = 29


def crc16_ccitt(data):
    """CRC-16/CCITT-FALSE：poly 0x1021、init 0xFFFF、不反射、xorout 0（与 crc16.c 一致）"""
    crc = 0xFFFF
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if (crc & 0x8000) else (crc << 1) & 0xFFFF
    return crc


def xor_checksum(data):
    v = 0
    for b in data:
        v ^= b
    return v


def build_frame(head, cmd, cpu, pkt_no, pkt_total, addr, payload):
    body = (struct.pack(">I", 26 + len(payload))
            + bytes([cmd & 0xFF, cpu & 0xFF])
            + struct.pack(">III", pkt_no, pkt_total, addr)
            + payload)
    return (struct.pack(">H", head) + body
            + struct.pack(">I", xor_checksum(payload))
            + struct.pack(">H", TAIL))


def parse_frame(data):
    if len(data) < 26:
        return None
    head, total_len, cmd, cpu, pkt_no, pkt_total, addr = struct.unpack(">HIBBIII", data[:20])
    if total_len != len(data):
        return None
    if struct.unpack(">H", data[-2:])[0] != TAIL:
        return None
    payload = data[20:-6]
    if struct.unpack(">I", data[-6:-2])[0] != xor_checksum(payload):
        return None
    return {"head": head, "cmd": cmd, "cpu": cpu, "pkt_no": pkt_no,
            "pkt_total": pkt_total, "addr": addr, "payload": payload}


class Probe(object):
    def __init__(self, group, port, timeout=0.6):
        self.group = group
        self.port = port
        self.timeout = timeout
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.sock.bind(("", port))
        mreq = socket.inet_aton(group) + socket.inet_aton("0.0.0.0")
        self.sock.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP, mreq)
        self.sock.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_TTL, 1)
        self.sock.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_LOOP, 1)
        self.sock.settimeout(self.timeout)
        self.results = []

    def close(self):
        try:
            self.sock.close()
        except OSError:
            pass

    # ---------- 收发 ----------

    def send(self, data):
        self.sock.sendto(data, (self.group, self.port))

    def drain(self, duration=0.15):
        """清掉残留（含自己刚发出的回环帧）"""
        end = time.time() + duration
        while time.time() < end:
            try:
                self.sock.recvfrom(4096)
            except (socket.timeout, OSError):
                return

    def recv_reply(self, cmd, timeout=None, sent=None):
        """收一条 0x44AA 且 cmd 匹配的应答；sent 用于排除自己的回环帧"""
        deadline = time.time() + (timeout if timeout is not None else self.timeout)
        while True:
            remain = deadline - time.time()
            if remain <= 0:
                return None
            self.sock.settimeout(remain)
            try:
                data, _ = self.sock.recvfrom(4096)
            except socket.timeout:
                return None
            except OSError:
                return None
            if sent is not None and data == sent:
                continue
            fr = parse_frame(data)
            if fr is None:
                continue
            if fr["head"] != HEAD_ACK or fr["cmd"] != cmd:
                continue
            return data

    def recv_any_reply(self, timeout, sent=None):
        deadline = time.time() + timeout
        while True:
            remain = deadline - time.time()
            if remain <= 0:
                return None
            self.sock.settimeout(remain)
            try:
                data, _ = self.sock.recvfrom(4096)
            except (socket.timeout, OSError):
                return None
            if sent is not None and data == sent:
                continue
            fr = parse_frame(data)
            if fr is not None and fr["head"] == HEAD_ACK:
                return data

    # ---------- 断言 ----------

    def check(self, name, ok, detail=""):
        self.results.append((name, bool(ok), detail))
        print("[%s] %s%s" % ("PASS" if ok else "FAIL", name, ("  " + detail) if detail else ""))
        return bool(ok)


def run(probe, cpu):
    port = PORT_BASE + cpu

    # T1：0x14 单次查询
    req = build_frame(HEAD_REQ, CMD_DEBUG_STATUS, cpu, 0, 1, 0, bytes([0]))
    probe.drain()
    probe.send(req)
    rep = probe.recv_reply(CMD_DEBUG_STATUS, sent=req)
    if rep is None:
        probe.check("T1 0x14 mode=0 收到 55 B", False, "无应答")
        print("  提示：UMSim_Convert.exe 是否已启动？CPU%d 是否在监听 %s:%d？"
              % (cpu, probe.group, probe.port))
        return
    else:
        fr = parse_frame(rep)
        st = fr["payload"]
        ok_len = (len(rep) == 55 and len(st) == DBG_LEN)
        magic, ver, r_cpu = struct.unpack(">HBB", st[:4])
        crc_ok = (len(st) == DBG_LEN and struct.unpack(">H", st[27:29])[0] == crc16_ccitt(st[:27]))
        probe.check("T1 0x14 mode=0 收到 55 B",
                    ok_len and magic == DBG_MAGIC and ver == DBG_VER and r_cpu == cpu and crc_ok,
                    "len=%d magic=0x%04X ver=%d cpu=%d crc=%s"
                    % (len(rep), magic, ver, r_cpu, "ok" if crc_ok else "bad"))

    # T2：空负载 0x14 == mode 0
    req = build_frame(HEAD_REQ, CMD_DEBUG_STATUS, cpu, 0, 1, 0, b"")
    probe.drain()
    probe.send(req)
    rep = probe.recv_reply(CMD_DEBUG_STATUS, sent=req)
    probe.check("T2 0x14 空负载等价 mode=0", rep is not None and len(rep) == 55,
                "len=%s" % (len(rep) if rep else "无应答"))

    # T3：0x01 回 OK，且回显包号/总包/地址
    req = build_frame(HEAD_REQ, CMD_RUN, cpu, 7, 1, 0x1000, b"")
    probe.drain()
    probe.send(req)
    rep = probe.recv_reply(CMD_RUN, sent=req)
    if rep is None:
        probe.check("T3 0x01 回 OK 并回显包号", False, "无应答")
    else:
        fr = parse_frame(rep)
        probe.check("T3 0x01 回 OK 并回显包号",
                    fr["payload"] == b"OK" and fr["pkt_no"] == 7
                    and fr["pkt_total"] == 1 and fr["addr"] == 0x1000,
                    "payload=%r pkt_no=%d addr=0x%X"
                    % (fr["payload"], fr["pkt_no"], fr["addr"]))

    # T4：0x02/0x03/0x04 回 OK
    for cmd, name in ((CMD_STOP, "0x02 停止"), (CMD_RESET, "0x03 复位"),
                      (CMD_RESET_AND_STOP, "0x04 停止并复位")):
        req = build_frame(HEAD_REQ, cmd, cpu, 0, 1, 0, b"")
        probe.drain()
        probe.send(req)
        rep = probe.recv_reply(cmd, sent=req)
        fr = parse_frame(rep) if rep else None
        probe.check("T4 %s 回 OK" % name, fr is not None and fr["payload"] == b"OK",
                    "payload=%r" % (fr["payload"] if fr else "无应答"))

    # T5/T6：已停用与未接入的命令都要明确回 UNSUPPORTED（不静默）
    for cmd, name in ((CMD_READ_DATA, "0x05 已停用"), (CMD_STRUCTURE, "0x08 未接入")):
        req = build_frame(HEAD_REQ, cmd, cpu, 0, 1, 0, b"")
        probe.drain()
        probe.send(req)
        rep = probe.recv_reply(cmd, sent=req)
        fr = parse_frame(rep) if rep else None
        probe.check("T5/T6 %s 回 UNSUPPORTED" % name,
                    fr is not None and fr["payload"] == b"UNSUPPORTED",
                    "payload=%r" % (fr["payload"] if fr else "无应答"))

    # T7：错 CPU 号 -> 不回
    wrong = (cpu + 1) % 6
    req = build_frame(HEAD_REQ, CMD_DEBUG_STATUS, wrong, 0, 1, 0, bytes([0]))
    probe.drain()
    probe.send(req)
    rep = probe.recv_any_reply(0.6, sent=req)
    probe.check("T7 错 CPU 号（cpu=%d）无应答" % wrong, rep is None,
                "收到 %d B" % len(rep) if rep else "正确静默")

    # T8：坏校验 -> 不回
    req = bytearray(build_frame(HEAD_REQ, CMD_DEBUG_STATUS, cpu, 0, 1, 0, bytes([0])))
    req[20] ^= 0xFF
    req = bytes(req)
    probe.drain()
    probe.send(req)
    rep = probe.recv_any_reply(0.6, sent=req)
    probe.check("T8 坏校验帧无应答", rep is None,
                "收到 %d B" % len(rep) if rep else "正确静默")

    # T9：0x44AA 帧头（模拟自身应答回环）-> 不回
    req = build_frame(HEAD_ACK, 0x77, cpu, 0, 1, 0, b"")
    probe.drain()
    probe.send(req)
    rep = probe.recv_any_reply(0.6, sent=req)
    probe.check("T9 0x44AA 帧头无二次应答", rep is None,
                "收到 %d B" % len(rep) if rep else "正确静默")

    # T10：mode=1 周期上报，mode=2 停
    req = build_frame(HEAD_REQ, CMD_DEBUG_STATUS, cpu, 0, 1, 0, bytes([1]))
    probe.drain()
    probe.send(req)
    first = probe.recv_reply(CMD_DEBUG_STATUS, sent=req)
    second = probe.recv_reply(CMD_DEBUG_STATUS, timeout=1.6, sent=req)
    probe.check("T10a 0x14 mode=1 先回一帧再周期上报",
                first is not None and second is not None,
                "首帧=%s 周期帧=%s" % ("有" if first else "无", "有" if second else "无"))

    req = build_frame(HEAD_REQ, CMD_DEBUG_STATUS, cpu, 0, 1, 0, bytes([2]))
    probe.drain()
    probe.send(req)
    stop_ack = probe.recv_reply(CMD_DEBUG_STATUS, sent=req)
    # 先丢掉「停止命令生效前已在途」的周期帧，再确认 2 个周期内没有任何帧
    probe.recv_any_reply(0.3, sent=req)
    extra = probe.recv_any_reply(2.2, sent=req)
    probe.check("T10b 0x14 mode=2 停周期上报",
                stop_ack is not None and extra is None,
                "停止应答=%s 后续帧=%s" % ("有" if stop_ack else "无",
                                            "有" if extra else "无"))

    # 收尾：停掉周期上报；再发 0x01 把实例恢复成「运行中」（否则界面上是「已停止」）
    probe.send(build_frame(HEAD_REQ, CMD_DEBUG_STATUS, cpu, 0, 1, 0, bytes([2])))
    time.sleep(0.05)
    probe.send(build_frame(HEAD_REQ, CMD_RUN, cpu, 0, 1, 0, b""))


def main():
    ap = argparse.ArgumentParser(description="TS04 判据探针（伪上位机）")
    ap.add_argument("--cpu", type=int, default=0, help="目标 CPU 号 0..5（默认 0）")
    ap.add_argument("--group", default=GROUP, help="组播组（默认 225.0.1.7）")
    ap.add_argument("--port", type=int, default=None, help="端口（默认 20001+cpu）")
    ap.add_argument("--repeat", type=int, default=1, help="连测轮数")
    args = ap.parse_args()

    if args.cpu < 0 or args.cpu > 5:
        print("cpu 必须在 0..5")
        return 2

    port = args.port if args.port else PORT_BASE + args.cpu
    print("目标：CPU%d  %s:%d" % (args.cpu, args.group, port))

    probe = None
    failed = 0
    try:
        probe = Probe(args.group, port)
        for i in range(args.repeat):
            if args.repeat > 1:
                print("--- 第 %d 轮 ---" % (i + 1))
            run(probe, args.cpu)
    except OSError as e:
        print("绑定 %s:%d 失败：%s" % (args.group, port, e))
        print("提示：端口被独占（非 SO_REUSEADDR 绑定）时无法与仿真程序共用，请先关掉占用该端口的进程。")
        return 3
    finally:
        if probe is not None:
            failed = sum(1 for _, ok, _ in probe.results if not ok)
            probe.close()

    if probe is None or not probe.results:
        print("没有执行任何判定项")
        return 2

    total = len(probe.results)
    print("\nTS04 probe: %d/%d passed, %d failed" % (total - failed, total, failed))
    if failed:
        for name, ok, detail in probe.results:
            if not ok:
                print("  FAIL %s  %s" % (name, detail))
    return 0 if failed == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
