#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""TS05 判据探针：伪上位机下发配置分片（0x12）→ 收 CfgAck（0x13）→ 查 NVM 文件

用法（先启动 UMSim_Convert.exe）：
    python ts05_probe.py                     # 测 CPU0，NVM 默认 x64/Debug/UMSim_Convert/nvm/cpu0
    python ts05_probe.py --cpu 3
    python ts05_probe.py --nvm-dir D:/path/to/nvm/cpu0
    python ts05_probe.py --dump-blob tmp.bin # 只把示例配置块写出来（给交叉校验用）

判定项（对应 00 号文 §7 TS05 判据）：
  T1  单片下发        -> 片 ack(OK) + 整包 ack(OK)；nvm_*.bin 大小=blob、内容逐字节一致
  T2  多片（3 片）     -> 每片 ack(OK)，末片后整包 ack(OK)；写另一槽
  T3  最大片 1416 B   -> 第一片负载 16+1400，被接受（不按 1400 上限丢片）
  T4  坏 CRC 片       -> ack(result=1)，该片不落位；重发正确片后仍能落盘
  T5  重复末片        -> 再收一次整包 ack（commit ack 丢失的补救）
  T6  version=3       -> 整包 ack(result=2 VER)
  T7  totalLen=9000   -> 片 ack(result=4 TOO_LARGE)
  T8  A/B 轮换        -> 连续两次下发，active.txt 的 slot 交替，旧槽文件保留

注意：本探针只验「协议与落盘」。NVM 掉电时序、擦写寿命、真实网络抖动不在覆盖内。
"""

import argparse
import os
import socket
import struct
import sys
import time

GROUP = "225.0.1.7"
PORT_BASE = 20001

HEAD_REQ = 0x33AA
HEAD_ACK = 0x44AA
TAIL = 0x55AA

CMD_CFG_DOWNLOAD = 0x12
CMD_CFG_ACK = 0x13

FRAG_MAGIC = 0x4652
FRAG_PAYLOAD_MAX = 1400
CFG_MAGIC = 0x574B4331
CFG_VERSION = 2
CFG_MAX_LEN = 8192
ACK_MAGIC = 0x4B41
ACK_FRAG_COMMIT = 0xFFFF

ACK_OK, ACK_CRC, ACK_VER, ACK_NVM, ACK_TOO_LARGE = 0, 1, 2, 3, 4


# ----------------------------------------------------------------------------
# 配置块 v2 编码（唯一依据：00 号文附录 A）
# ----------------------------------------------------------------------------

def _u8(v):
    return struct.pack(">B", v & 0xFF)


def _u16(v):
    return struct.pack(">H", v & 0xFFFF)


def _u32(v):
    return struct.pack(">I", v & 0xFFFFFFFF)


def crc16(data):
    crc = 0xFFFF
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if (crc & 0x8000) else (crc << 1) & 0xFFFF
    return crc


def build_blob(seq, sample_count=4, version=CFG_VERSION, go_mode=0, auto_go_cycle=0):
    """按附录 A 造一个 v2 配置块：2 个点 / N 个样本 / 1 条写回 / 1 条波形"""
    p = bytearray()

    points = [(0, 0x00001000, 1, 10, 0, 4),
              (1, 0x00001010, 1, 9, 0, 1)]
    p += _u8(len(points))
    for pp_id, addr, enable, prio, trig, duty in points:
        p += _u8(pp_id) + _u32(addr) + _u8(enable) + _u8(prio) + _u32(trig) + _u8(duty)

    p += _u16(sample_count)
    for i in range(sample_count):
        p += _u32(0x100 + i)                        # var_id
        p += _u32(0x00401000 + 4 * i)               # addr
        p += _u8(6)                                 # type = f32
        p += _u8(4)                                 # width
        p += _u8(0)                                 # cpu_id
        p += _u8(1)                                 # pp_id
        p += _u16(i * 2)                            # slot

    p += _u16(1)                                    # write_cnt
    p += _u32(0x00401006) + _u8(1) + _u8(2)         # addr / type u16 / width
    p += _u32(1000) + _u32(10) + _u32(20)           # target / start / end
    p += _u8(2) + _u16(4)                           # pp_id / slot

    p += _u16(1)                                    # wave_cnt
    p += _u8(1) + _u8(6) + _u8(4)                   # wave_type 阶跃 / target f32 / width
    p += _u32(1 << 16)                              # amp = 1.0 Q16.16
    p += _u32(1) + _u32(1)                          # freq / freq_end
    p += _u32(5) + _u32(15)                         # start / end cycle
    p += _u32(0x00401000)                           # target_addr
    p += _u8(0) + _u8(0) + _u16(0)                  # inject_mode / pp_id / slot

    p += _u8(go_mode)
    p += _u32(auto_go_cycle)

    blk = bytearray()
    blk += _u32(CFG_MAGIC) + _u16(version) + _u16(len(p)) + _u32(seq)
    blk += p
    blk += _u16(crc16(bytes(blk)))
    return bytes(blk)


def build_frag(blob, idx, cnt, bad_crc=False, force_total=None):
    off = idx * FRAG_PAYLOAD_MAX
    data = blob[off:off + FRAG_PAYLOAD_MAX]
    crc = crc16(data)
    if bad_crc:
        crc ^= 0x5A5A
    head = (struct.pack(">H", FRAG_MAGIC)
            + struct.pack(">I", force_total if force_total else len(blob))
            + struct.pack(">H", idx)
            + struct.pack(">H", cnt)
            + struct.pack(">I", off)
            + struct.pack(">H", crc))
    return head + data


def frag_count(blob):
    return (len(blob) + FRAG_PAYLOAD_MAX - 1) // FRAG_PAYLOAD_MAX


# ----------------------------------------------------------------------------
# 帧
# ----------------------------------------------------------------------------

def xor_cs(data):
    v = 0
    for b in data:
        v ^= b
    return v


def build_frame(cmd, cpu, payload, pkt_no=0, pkt_total=1, addr=0):
    body = (struct.pack(">I", 26 + len(payload)) + bytes([cmd & 0xFF, cpu & 0xFF])
            + struct.pack(">III", pkt_no, pkt_total, addr) + payload)
    return (struct.pack(">H", HEAD_REQ) + body
            + struct.pack(">I", xor_cs(payload)) + struct.pack(">H", TAIL))


def parse_frame(data):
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


class Probe(object):
    def __init__(self, group, port, timeout=0.5):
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
        self.sock.settimeout(timeout)
        self.results = []

    def close(self):
        try:
            self.sock.close()
        except OSError:
            pass

    def send(self, data):
        self.sock.sendto(data, (self.group, self.port))

    def drain(self, duration=0.12):
        end = time.time() + duration
        while time.time() < end:
            try:
                self.sock.recvfrom(4096)
            except (socket.timeout, OSError):
                return

    def wait_ack(self, pred, timeout=None, sent=None):
        """等一条 0x44AA/0x13 的 CfgAck，pred(ackdict) 为真则返回"""
        deadline = time.time() + (timeout if timeout is not None else self.timeout)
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
            if fr is None or fr["head"] != HEAD_ACK or fr["cmd"] != CMD_CFG_ACK:
                continue
            ack = parse_ack(fr["payload"])
            if ack is None:
                continue
            if pred(ack):
                return ack

    def check(self, name, ok, detail=""):
        self.results.append((name, bool(ok), detail))
        print("[%s] %s%s" % ("PASS" if ok else "FAIL", name, ("  " + detail) if detail else ""))
        return bool(ok)


def parse_ack(payload):
    if len(payload) < 12:
        return None
    magic, cpu, result, frag_idx, seq, crc = struct.unpack(">HBBHIH", payload[:12])
    if magic != ACK_MAGIC:
        return None
    return dict(cpu=cpu, result=result, frag_idx=frag_idx, seq=seq)


def send_download(probe, cpu, blob, bad_frag=None, bad_crc=False, retries=3):
    """停等下发；返回 (片 ack 列表, 整包 ack 或 None)"""
    cnt = frag_count(blob)
    acks = []
    for i in range(cnt):
        data = build_frag(blob, i, cnt, bad_crc=(bad_crc and i == bad_frag))
        frame = build_frame(CMD_CFG_DOWNLOAD, cpu, data)
        ack = None
        for _ in range(retries):
            probe.drain(0.05)
            probe.send(frame)
            ack = probe.wait_ack(lambda a, idx=i: a["frag_idx"] == idx, sent=frame)
            if ack is not None:
                break
        acks.append(ack)
        if ack is None or ack["result"] != ACK_OK:
            return acks, None          # 片失败：不再往下发（与上位机停等一致）
    commit = probe.wait_ack(lambda a: a["frag_idx"] == ACK_FRAG_COMMIT, timeout=2.0)
    return acks, commit


def read_file(path):
    try:
        with open(path, "rb") as f:
            return f.read()
    except OSError:
        return None


def read_active(nvm_dir):
    data = read_file(os.path.join(nvm_dir, "active.txt"))
    if data is None:
        return None
    text = data.decode("ascii", "replace")
    out = {}
    for line in text.splitlines():
        if "=" in line:
            k, v = line.split("=", 1)
            out[k.strip()] = v.strip()
    return out


def run(probe, cpu, nvm_dir):
    print("NVM 目录：%s" % nvm_dir)

    # ---------- T1 单片 ----------
    blob = build_blob(seq=101, sample_count=2)
    probe.drain()
    acks, commit = send_download(probe, cpu, blob)
    probe.check("T1a 单片：片 ack OK", acks and acks[0] and acks[0]["result"] == ACK_OK,
                "cnt=%d" % frag_count(blob))
    probe.check("T1b 单片：整包 ack OK", commit is not None and commit["result"] == ACK_OK,
                "commit=%s" % (commit,))

    act = read_active(nvm_dir)
    slot = act.get("slot") if act else None
    path = os.path.join(nvm_dir, "nvm_%s.bin" % slot) if slot else None
    data = read_file(path) if path else None
    probe.check("T1c NVM 文件大小 = blob", data is not None and len(data) == len(blob),
                "size=%s blob=%d" % (len(data) if data is not None else "无", len(blob)))
    probe.check("T1d NVM 内容逐字节一致", data == blob)
    probe.check("T1e active.txt seq=101", act is not None and act.get("seq") == "101",
                "active=%s" % (act,))
    first_slot = slot

    # ---------- T2 多片 + T3 最大片 ----------
    blob2 = build_blob(seq=102, sample_count=210)      # 210*14 ≈ 2.9 KB → 3 片
    cnt2 = frag_count(blob2)
    probe.drain()
    acks2, commit2 = send_download(probe, cpu, blob2)
    probe.check("T2a 多片：每片都 ack OK",
                len(acks2) == cnt2 and all(a and a["result"] == ACK_OK for a in acks2),
                "cnt=%d acks=%s" % (cnt2, [a["result"] if a else None for a in acks2]))
    probe.check("T2b 多片：整包 ack OK", commit2 is not None and commit2["result"] == ACK_OK)
    probe.check("T3 最大片负载 1416 B 被接受", cnt2 >= 2 and len(build_frag(blob2, 0, cnt2)) == 1416,
                "frag0=%d B" % len(build_frag(blob2, 0, cnt2)))

    act2 = read_active(nvm_dir)
    slot2 = act2.get("slot") if act2 else None
    data2 = read_file(os.path.join(nvm_dir, "nvm_%s.bin" % slot2)) if slot2 else None
    probe.check("T2c 写另一槽（A/B 轮换）", slot2 is not None and slot2 != first_slot,
                "%s -> %s" % (first_slot, slot2))
    probe.check("T2d 新槽内容 = blob2", data2 == blob2,
                "size=%s blob=%d" % (len(data2) if data2 is not None else "无", len(blob2)))

    # ---------- T4 坏 CRC ----------
    blob4 = build_blob(seq=103, sample_count=3)
    probe.drain()
    acks4, commit4 = send_download(probe, cpu, blob4, bad_frag=0, bad_crc=True, retries=1)
    probe.check("T4a 坏 CRC 片回 result=1", acks4 and acks4[0] and acks4[0]["result"] == ACK_CRC,
                "ack=%s" % (acks4[0] if acks4 else None))
    probe.check("T4b 坏片后没有整包 ack", commit4 is None)
    probe.check("T4c 坏 CRC 未改动 NVM", read_active(nvm_dir) == act2)

    acks4b, commit4b = send_download(probe, cpu, blob4)
    probe.check("T4d 重发正确片后能落盘", commit4b is not None and commit4b["result"] == ACK_OK)

    # ---------- T5 重复末片 → 重发整包 ack ----------
    cnt5 = frag_count(blob4)
    last = build_frag(blob4, cnt5 - 1, cnt5)
    frame = build_frame(CMD_CFG_DOWNLOAD, cpu, last)
    probe.drain()
    probe.send(frame)
    frag_ack = probe.wait_ack(lambda a: a["frag_idx"] == cnt5 - 1, sent=frame)
    again = probe.wait_ack(lambda a: a["frag_idx"] == ACK_FRAG_COMMIT, timeout=1.5, sent=frame)
    probe.check("T5 重复末片 → 再回一次整包 ack",
                frag_ack is not None and again is not None and again["result"] == ACK_OK,
                "frag=%s commit=%s" % (frag_ack, again))

    # ---------- T6 version=3 ----------
    blob6 = build_blob(seq=104, sample_count=2, version=3)
    probe.drain()
    _, commit6 = send_download(probe, cpu, blob6)
    probe.check("T6 version=3 → 整包 result=2", commit6 is not None and commit6["result"] == ACK_VER,
                "commit=%s" % (commit6,))

    # ---------- T7 totalLen 过大 ----------
    dummy = b"\xAB" * FRAG_PAYLOAD_MAX
    frag = (struct.pack(">H", FRAG_MAGIC) + struct.pack(">I", 9000)
            + struct.pack(">H", 0) + struct.pack(">H", 7) + struct.pack(">I", 0)
            + struct.pack(">H", crc16(dummy)) + dummy)
    frame = build_frame(CMD_CFG_DOWNLOAD, cpu, frag)
    probe.drain()
    probe.send(frame)
    ack7 = probe.wait_ack(lambda a: a["frag_idx"] == 0, sent=frame)
    probe.check("T7 totalLen=9000 → result=4", ack7 is not None and ack7["result"] == ACK_TOO_LARGE,
                "ack=%s" % (ack7,))

    # ---------- T8 再下一次，确认 A/B 继续轮换 ----------
    before8 = read_active(nvm_dir)
    blob8 = build_blob(seq=105, sample_count=4)
    probe.drain()
    _, commit8 = send_download(probe, cpu, blob8)
    act8 = read_active(nvm_dir)
    probe.check("T8a 第三次下发成功", commit8 is not None and commit8["result"] == ACK_OK)
    probe.check("T8b 槽位相对上次切换（A/B 轮换）",
                act8 is not None and before8 is not None and act8.get("slot") != before8.get("slot"),
                "%s -> %s" % (before8.get("slot") if before8 else "?", act8.get("slot") if act8 else "?"))
    probe.check("T8c 上一版所在槽文件仍保留",
                before8 is not None
                and read_file(os.path.join(nvm_dir, "nvm_%s.bin" % before8.get("slot"))) is not None)


def main():
    ap = argparse.ArgumentParser(description="TS05 判据探针（配置下发 + NVM 落盘）")
    ap.add_argument("--cpu", type=int, default=0)
    ap.add_argument("--group", default=GROUP)
    ap.add_argument("--port", type=int, default=None)
    ap.add_argument("--nvm-dir", default=None, help="NVM 目录，默认 x64/Debug/UMSim_Convert/nvm/cpuN")
    ap.add_argument("--dump-blob", default=None, help="只写出一个示例块到该路径后退出")
    args = ap.parse_args()

    if args.dump_blob:
        blob = build_blob(seq=101, sample_count=4)
        with open(args.dump_blob, "wb") as f:
            f.write(blob)
        print("写出 %d B：%s" % (len(blob), args.dump_blob))
        return 0

    if args.cpu < 0 or args.cpu > 5:
        print("cpu 必须在 0..5")
        return 2

    port = args.port if args.port else PORT_BASE + args.cpu
    nvm_dir = args.nvm_dir
    if nvm_dir is None:
        here = os.path.dirname(os.path.abspath(__file__))
        root = os.path.abspath(os.path.join(here, "..", "..", ".."))
        nvm_dir = os.path.join(root, "x64", "Debug", "UMSim_Convert", "nvm", "cpu%d" % args.cpu)

    print("目标：CPU%d  %s:%d" % (args.cpu, args.group, port))
    probe = None
    failed = 0
    try:
        probe = Probe(args.group, port)
        run(probe, args.cpu, nvm_dir)
    except OSError as e:
        print("绑定 %s:%d 失败：%s（先关掉占用该端口的进程）" % (args.group, port, e))
        return 3
    finally:
        if probe is not None:
            failed = sum(1 for _, ok, _ in probe.results if not ok)
            probe.close()

    total = len(probe.results) if probe else 0
    print("\nTS05 probe: %d/%d passed, %d failed" % (total - failed, total, failed))
    if failed:
        for name, ok, detail in probe.results:
            if not ok:
                print("  FAIL %s  %s" % (name, detail))
    return 0 if failed == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
