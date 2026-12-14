#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""TS04 探针自校验（**不是目标机**，只用来证明 ts04_probe.py 本身没错）

做法：本脚本先在子进程里起一个最小假目标机（按 00 号文 §7 TS04 的语义实现），
再用 ts04_probe.py 去打它。假目标机与 C++ 实现（TargetSim/TsInstance.cpp）
是两份独立代码，所以 13/13 通过只说明「探针的帧口径/超时/过滤写对了」，
**不能替代**对真实仿真程序的验证。

用法：
    python ts04_probe_selfcheck.py

期望：最后一行 TS04 probe: 13/13 passed, 0 failed，且本脚本打印 SELFCHECK OK。
端口占用时先关掉正在运行的 UMSim_Convert.exe（它与本脚本共用 20001）。
"""

import os
import socket
import struct
import subprocess
import sys
import threading
import time

GROUP = "225.0.1.7"
PORT = 20001
HEAD_REQ = 0x33AA
HEAD_ACK = 0x44AA
TAIL = 0x55AA
HERE = os.path.dirname(os.path.abspath(__file__))


def crc16(data):
    crc = 0xFFFF
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if (crc & 0x8000) else (crc << 1) & 0xFFFF
    return crc


def xor_cs(data):
    v = 0
    for b in data:
        v ^= b
    return v


def build(head, cmd, cpu, pkt_no, pkt_total, addr, payload):
    body = (struct.pack(">I", 26 + len(payload)) + bytes([cmd & 0xFF, cpu & 0xFF])
            + struct.pack(">III", pkt_no, pkt_total, addr) + payload)
    return (struct.pack(">H", head) + body
            + struct.pack(">I", xor_cs(payload)) + struct.pack(">H", TAIL))


def parse(data):
    if len(data) < 26:
        return None
    head, ln, cmd, cpu, pkt_no, pkt_total, addr = struct.unpack(">HIBBIII", data[:20])
    if ln != len(data) or struct.unpack(">H", data[-2:])[0] != TAIL:
        return None
    payload = data[20:-6]
    if struct.unpack(">I", data[-6:-2])[0] != xor_cs(payload):
        return None
    return dict(head=head, cmd=cmd, cpu=cpu, pkt_no=pkt_no, pkt_total=pkt_total,
                addr=addr, payload=payload)


class MockTarget(object):
    """按 TS04 语义的最小实现：回环/错号/坏校验静默，0x14 回 29 B，0x05/0x08 回 UNSUPPORTED"""

    def __init__(self, cpu=0):
        self.cpu = cpu
        self.periodic = False
        self.state = 1
        self.lock = threading.Lock()
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.sock.bind(("", PORT))
        mreq = socket.inet_aton(GROUP) + socket.inet_aton("0.0.0.0")
        self.sock.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP, mreq)
        self.sock.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_TTL, 1)
        self.sock.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_LOOP, 1)
        self.sock.settimeout(0.2)
        threading.Thread(target=self._ticker, daemon=True).start()

    def _send(self, data):
        self.sock.sendto(data, (GROUP, PORT))

    def _status(self):
        st = (struct.pack(">HBBBBBBB", 0x4453, 1, self.cpu, self.state, 0x00, 2, 0xFF, 0xFF)
              + struct.pack(">HH", 0, 0) + struct.pack(">III", 0, 0, 0) + struct.pack(">H", 0))
        st += struct.pack(">H", crc16(st))
        self._send(build(HEAD_ACK, 0x14, self.cpu, 0, 1, 0, st))

    def _ticker(self):
        while True:
            time.sleep(1.0)
            with self.lock:
                if self.periodic:
                    self._status()

    def serve(self):
        while True:
            try:
                data, _ = self.sock.recvfrom(4096)
            except socket.timeout:
                continue
            fr = parse(data)
            if fr is None or fr["head"] != HEAD_REQ or fr["cpu"] != self.cpu:
                continue
            cmd = fr["cmd"]
            if cmd == 0x14:
                mode = fr["payload"][0] if fr["payload"] else 0
                with self.lock:
                    if mode == 1:
                        self.periodic = True
                    elif mode == 2:
                        self.periodic = False
                self._status()
            elif cmd in (0x01, 0x02, 0x03, 0x04):
                with self.lock:
                    if cmd == 0x01:
                        self.state = 2
                    elif cmd in (0x02, 0x04):
                        self.state = 1
                self._send(build(HEAD_ACK, cmd, self.cpu, fr["pkt_no"], fr["pkt_total"],
                                 fr["addr"], b"OK"))
            else:
                self._send(build(HEAD_ACK, cmd, self.cpu, fr["pkt_no"], fr["pkt_total"],
                                 fr["addr"], b"UNSUPPORTED"))


def main():
    if "--serve" in sys.argv:
        MockTarget(0).serve()
        return 0

    probe = os.path.join(HERE, "ts04_probe.py")
    if not os.path.exists(probe):
        print("找不到 ts04_probe.py（应与本脚本同目录）")
        return 2

    proc = subprocess.Popen([sys.executable, os.path.abspath(__file__), "--serve"],
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        time.sleep(1.0)
        rc = subprocess.call([sys.executable, probe])
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=3)
        except Exception:
            proc.kill()

    print("\nSELFCHECK %s（只证明探针口径正确；目标机实现仍需用真程序跑）"
          % ("OK" if rc == 0 else "FAILED"))
    return rc


if __name__ == "__main__":
    sys.exit(main())
