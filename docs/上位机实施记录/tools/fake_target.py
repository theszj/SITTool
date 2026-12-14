#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
fake_target.py —— 假目标机（UDP 组播），用于无实机时走查上位机数据链（S17）

它做什么：
  1) 加入 225.0.1.7:20001~20006（cpuId 0~5，BFCC 无以太网不参与）
  2) 收 0x12 配置分片下发（负载 = 16B FragHeader + 数据），逐片回 0x13 CfgAck，
     全部收齐后回"整包回执"（fragIdx=0xFFFF）—— 这就是"配置已落盘"
  3) 从配置块里取出 config_seq（偏移 8，大端），回传帧的 flags.bit7 用它，
     否则上位机会判"配置序号不匹配"而不回填（硬规则 4）
  4) 每 10ms 发一帧周期回传（帧头 0xFFFF），group 0 起，每帧 14 槽 × 4B 大端
  5) 可选：丢包模拟（--drop-every）、回传中断（--stop-after）、多组（--groups）
  6) **S04：应答 0x14 调试状态帧**（U40 提案 v1，29B 负载）—— 支持单次查询(mode=0)、
     启/停周期上报(1/2)；可用 --reboot-after-download 模拟"下电重上电"，
     无实机也能验"已落盘→橙 / 重启后→绿"的两次上电语义

帧格式来源（与代码 1:1 复刻，不猜）：
  · 命令帧：shared/proto/proto_def.h §3 + SITTool/data/ConfigInfo.cpp parsePackData
      head(2)=0x44AA | len(4,=整帧字节数) | cmd(1) | cpu(1) | pktNo(4) | pktTotal(4)
      | addr(4) | payload(N) | checksum(4,=负载逐字节异或) | tail(2)=0x55AA
      固定开销 = 26
  · CfgAck 负载（12B）：magic(2)=0x4B41 | cpuId(1) | result(1) | fragIdx(2) | seq(4) | crc(2)
  · 周期回传帧：head(2)=0xFFFF | pktSeq(2) | groupId(1) | flags(1) | payload(N) | checksum(2)
      checksum = 负载逐字节异或；payload = 槽位值 × 4B 大端
  · 配置块：magic(4)="WKC1" | version(2) | payloadLen(2) | seq(4) ...（seq 在偏移 8）

用法：
  python fake_target.py --selftest          # 只跑编码/解码自检，不碰网络
  python fake_target.py --dryrun            # 打印将要发送的帧（十六进制）
  python fake_target.py                     # 起 6 台假目标机
  python fake_target.py --cpu 0             # 只起 FCC1CPU1
  python fake_target.py --drop-every 100    # 每 100 帧丢 1 帧（验丢包率转红）
  python fake_target.py --stop-after 30     # 30 秒后停发（验"回传中断"）
  python fake_target.py --no-download-ack   # 只发数据，不响应配置下发
  python fake_target.py --reboot-after-download 5   # 落盘 5 秒后模拟重新上电（验"已生效"转绿）

⚠ 定位：**辅助走查工具**。编码/解码按代码复刻并自检，但没有和飞控方的真实
   目标机对拍过；若上位机不认，先看它打印的"收到/发出"日志，再对 proto_def.h。
"""

import argparse
import math
import socket
import struct
import sys
import time

# ---------------- 协议常量（与 proto_def.h 保持一致） ----------------
HEAD_CMD_REQ = 0x33AA
HEAD_CMD_ACK = 0x44AA
TAIL_CMD = 0x55AA
HEAD_TX_FRAME = 0xFFFF          # SIT_HEAD_TX_FRAME 目前是"未冻结"哨兵，落地时替换

CMD_RUN = 0x01
CMD_STOP = 0x02
CMD_RESET = 0x03
CMD_RESET_AND_STOP = 0x04
CMD_SOLIDIFY = 0x09
CMD_ADDR_QUERY = 0x10
CMD_SPACE_INFO = 0x11
CMD_CFG_DOWNLOAD = 0x12
CMD_CFG_ACK = 0x13
CMD_DEBUG_STATUS = 0x14

CFG_ACK_MAGIC = 0x4B41
CFG_ACK_LEN = 12
CFG_ACK_FRAG_COMMIT = 0xFFFF
CFG_ACK_OK = 0
CFG_ACK_CRC = 1

FRAG_MAGIC = 0x4652
FRAG_HEADER_LEN = 16

# 0x14 调试状态帧负载（U40 提案 v1，29 B 大端）
DBG_STATUS_MAGIC = 0x4453
DBG_STATUS_VER = 1
DBG_STATUS_LEN = 29

# state
DBG_STATE_BOOT = 0
DBG_STATE_READY = 1
DBG_STATE_RUN = 2
DBG_STATE_DEGRADED = 3
DBG_STATE_SAFE_MODE = 4
DBG_STATE_FAULT = 5

# flags
DBG_FLAG_CONFIG_VALID = 0x01
DBG_FLAG_GO_ACTIVE = 0x40

CMD_FRAME_FIXED = 26            # 头2+长4+命令1+CPU1+包号4+总包4+地址4+校验4+尾2
SLOT_BYTES = 4
SLOTS_PER_PKT = 14
CFG_SEQ_OFFSET = 8              # 配置块：magic4+version2+payloadLen2 之后
GROUP_ADDR = "225.0.1.7"
PORT_BASE = 20001


def xor_checksum(data):
    """负载逐字节异或（C++ doChecksum 的口径：结果是 0~255 的整数）"""
    v = 0
    for b in data:
        v ^= b
    return v


def build_cmd_frame(cmd_type, cpu_id, pkt_no, pkt_total, addr, payload,
                    head=HEAD_CMD_ACK):
    """按 parsePackData 的口径组命令帧。

    head 必须区分方向：上位机→目标机是 0x33AA（SIT_HEAD_CMD_REQ），
    目标机→上位机是 0x44AA（SIT_HEAD_CMD_ACK）。本工具只负责"回复"，
    默认 0x44AA；自检里组"下发帧"时要显式传 0x33AA。
    """
    total_len = CMD_FRAME_FIXED + len(payload)
    return (
        struct.pack(">H", head)
        + struct.pack(">I", total_len)
        + struct.pack(">B", cmd_type)
        + struct.pack(">B", cpu_id)
        + struct.pack(">I", pkt_no)
        + struct.pack(">I", pkt_total)
        + struct.pack(">I", addr)
        + payload
        + struct.pack(">I", xor_checksum(payload))
        + struct.pack(">H", TAIL_CMD)
    )


def parse_cmd_frame(data):
    """按 parsePackData 的口径解帧；返回 dict，失败返回 None"""
    if len(data) < CMD_FRAME_FIXED:
        return None
    head, total_len, cmd, cpu, pkt_no, pkt_total, addr = struct.unpack(">HIBBIII", data[:20])
    if head not in (HEAD_CMD_REQ, HEAD_CMD_ACK):
        return None
    if total_len != len(data):
        return None
    payload = data[20:total_len - 6]
    checksum = struct.unpack(">I", data[total_len - 6:total_len - 2])[0]
    tail = struct.unpack(">H", data[total_len - 2:total_len])[0]
    if checksum != xor_checksum(payload) or tail != TAIL_CMD:
        return None
    return {"head": head, "cmd": cmd, "cpu": cpu, "pkt_no": pkt_no,
            "pkt_total": pkt_total, "addr": addr, "payload": payload}


def build_cfg_ack(cpu_id, result, frag_idx, seq, crc=0):
    payload = struct.pack(">HBBHIH", CFG_ACK_MAGIC, cpu_id, result, frag_idx, seq, crc)
    assert len(payload) == CFG_ACK_LEN
    return build_cmd_frame(CMD_CFG_ACK, cpu_id, 0, 0, 0, payload)


def crc16_ccitt(data, crc=0xFFFF):
    """CRC-16/CCITT-FALSE（与 shared/proto/crc16.c 同参数：poly 0x1021, init 0xFFFF）"""
    for b in data:
        crc ^= (b << 8) & 0xFFFF
        for _ in range(8):
            if crc & 0x8000:
                crc = ((crc << 1) ^ 0x1021) & 0xFFFF
            else:
                crc = (crc << 1) & 0xFFFF
    return crc


def build_dbg_status(cpu_id, state=DBG_STATE_RUN, flags=(DBG_FLAG_CONFIG_VALID | DBG_FLAG_GO_ACTIVE),
                     go_state=1, bp_used=5, bp_limit=8, unreg_mask=0, miss_mask=0,
                     boot_seq=1, config_seq=0, cycle_counter=0, tx_drop=0):
    """0x14 负载 v1，29 B（U40 §三）。crc 覆盖前 27 B。"""
    body = struct.pack(
        ">HBBBBBBBHHIIIH",
        DBG_STATUS_MAGIC, DBG_STATUS_VER, cpu_id & 0xFF,
        state & 0xFF, flags & 0xFF, go_state & 0xFF,
        bp_used & 0xFF, bp_limit & 0xFF,
        unreg_mask & 0xFFFF, miss_mask & 0xFFFF,
        boot_seq & 0xFFFFFFFF, config_seq & 0xFFFFFFFF,
        cycle_counter & 0xFFFFFFFF, tx_drop & 0xFFFF)
    assert len(body) == DBG_STATUS_LEN - 2
    return body + struct.pack(">H", crc16_ccitt(body))


def build_dbg_status_frame(cpu_id, **kw):
    return build_cmd_frame(CMD_DEBUG_STATUS, cpu_id, 0, 1, 0, build_dbg_status(cpu_id, **kw))



def build_tx_frame(pkt_seq, group_id, flags, slots):
    """slots: list[int]（每项 4 字节大端）"""
    payload = b"".join(struct.pack(">I", s & 0xFFFFFFFF) for s in slots)
    return (
        struct.pack(">HHBB", HEAD_TX_FRAME, pkt_seq & 0xFFFF, group_id & 0xFF, flags & 0xFF)
        + payload
        + struct.pack(">H", xor_checksum(payload))
    )


def parse_tx_frame(data):
    """与 TxFrameReceiver::parseTxFrame 同口径（自检用）"""
    if len(data) < 8:
        return None
    head, seq, group, flags = struct.unpack(">HHBB", data[:6])
    if head != HEAD_TX_FRAME:
        return None
    payload = data[6:len(data) - 2]
    checksum = struct.unpack(">H", data[len(data) - 2:])[0]
    if checksum != xor_checksum(payload):
        return None
    return {"seq": seq, "group": group, "flags": flags, "payload": payload}


def make_slots(group_id, tick):
    """造一批"看得见"的数据：第 0 槽是计数、第 1 槽是正弦、其余是计数+槽号"""
    slots = [tick & 0xFFFF]
    slots.append(int(10000 * math.sin(tick / 20.0)) & 0xFFFFFFFF)
    for i in range(2, SLOTS_PER_PKT):
        slots.append(((group_id + 1) << 16) + ((tick + i) & 0xFFFF))
    return slots


class FakeCpu(object):
    def __init__(self, cpu_id, group_addr, port_base, verbose, ack_download,
                 boot_seq=1, bp_limit=8, status_period=1.0, reboot_after_download=0.0):
        self.cpu_id = cpu_id
        self.port = port_base + cpu_id
        self.group = group_addr
        self.verbose = verbose
        self.ack_download = ack_download

        self.seq = 0                 # 从配置块里读出来的 config_seq（flags.bit7 与 CfgAck 用）
        self.seq_known = False

        # ---- S04：0x14 状态帧 ----
        self.boot_seq = boot_seq             # 上电序号（"重启"时 +1）
        self.bp_limit = bp_limit
        self.active_seq = 0                  # **正在跑**的配置 seq：只有"重启"后才变成 pending
        self.pending_seq = 0                 # 已落盘、等下次上电生效
        self.cycle = 0                       # 上电起算控制周期数
        self.tx_drop = 0
        self.status_period = status_period   # 秒；<=0 表示只在被查询时回
        self.status_on = False               # mode=1 之后才周期上报
        self.next_status = 0.0
        self.reboot_at = 0.0                 # 模拟"下电重上电"的时刻（0=不模拟）
        self.reboot_delay = reboot_after_download

        # 计数（心跳行用：一眼看出"有没有作用"）
        self.req_count = 0                   # 收到的 0x14 请求条数
        self.status_count = 0                # 已发出的状态帧条数
        self.frag_count = 0                  # 收到的配置片数

        # 回传帧包号：每 CPU 一个自增计数器。上位机的缺口检测是按 CPU 做的
        # （TxFrameReceiver::expectSeq），多组必须共用一个计数器，否则每组都算跳号。
        self.tx_seq = 0
        self.blob = bytearray()
        self.total_len = 0
        self.frag_cnt = 0
        self.frag_seen = set()

        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.sock.bind(("", self.port))
        mreq = socket.inet_aton(self.group) + socket.inet_aton("0.0.0.0")
        self.sock.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP, mreq)
        self.sock.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_TTL, 1)
        self.sock.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_LOOP, 1)
        self.sock.settimeout(0.002)

    def send(self, frame):
        self.sock.sendto(frame, (self.group, self.port))

    def log(self, text):
        if self.verbose:
            print("[CPU%d] %s" % (self.cpu_id, text))

    # ---- 收：配置下发 / 系统命令 ----
    def poll(self):
        while True:
            try:
                data, _ = self.sock.recvfrom(4096)
            except socket.timeout:
                return
            except OSError:
                return
            frame = parse_cmd_frame(data)
            if frame is None:
                continue
            if frame["head"] != HEAD_CMD_REQ:
                continue
            self.on_cmd(frame)

    def on_cmd(self, frame):
        cmd = frame["cmd"]
        if cmd == CMD_CFG_DOWNLOAD:
            self.on_download(frame)
            return

        # S04：0x14 调试状态（1 字节 mode，空负载 = 单次查询）
        if cmd == CMD_DEBUG_STATUS:
            self.on_status_request(frame)
            return

        # 系统命令：上位机按负载里有没有 "OK"/"success" 判成功
        if cmd == CMD_SOLIDIFY:
            reply = b"success"
        elif cmd in (CMD_RUN, CMD_STOP, CMD_RESET, CMD_RESET_AND_STOP,
                     CMD_ADDR_QUERY, CMD_SPACE_INFO):
            reply = b"OK"
        else:
            return
        self.send(build_cmd_frame(cmd, self.cpu_id, frame["pkt_no"], frame["pkt_total"],
                                 frame["addr"], reply))
        self.log("回复命令 0x%02X -> %s" % (cmd, reply.decode("ascii", "replace")))

    def on_download(self, frame):
        payload = frame["payload"]
        if len(payload) < FRAG_HEADER_LEN:
            return
        magic, total_len, frag_idx, frag_cnt, frag_off, frag_crc = struct.unpack(
            ">HIHHIH", payload[:FRAG_HEADER_LEN])
        if magic != FRAG_MAGIC:
            self.log("配置片 magic 不对：0x%04X（期望 0x%04X）" % (magic, FRAG_MAGIC))
            return

        data = payload[FRAG_HEADER_LEN:]
        self.frag_count += 1
        if self.total_len != total_len:
            self.total_len = total_len
            self.blob = bytearray(total_len)
            self.frag_seen = set()
        self.frag_cnt = frag_cnt
        self.blob[frag_off:frag_off + len(data)] = data
        if frag_idx not in self.frag_seen:
            self.frag_seen.add(frag_idx)
            self.log("收到配置片 %d/%d（off=%d, %dB）" % (frag_idx + 1, frag_cnt, frag_off, len(data)))

        if not self.ack_download:
            return

        # 先回分片 ack（停等重传：不回就 3 次超时）
        self.send(build_cfg_ack(self.cpu_id, CFG_ACK_OK, frag_idx, self.seq))

        if len(self.frag_seen) >= frag_cnt:
            # 全部片到齐 —— 读 config_seq，再回整包回执
            if len(self.blob) >= CFG_SEQ_OFFSET + 4:
                self.seq = struct.unpack(">I", bytes(self.blob[CFG_SEQ_OFFSET:CFG_SEQ_OFFSET + 4]))[0]
                self.seq_known = True
            self.send(build_cfg_ack(self.cpu_id, CFG_ACK_OK, CFG_ACK_FRAG_COMMIT, self.seq))
            self.log("配置收齐：%d 字节，config_seq=%d（flags.bit7=%d）"
                     % (self.total_len, self.seq, self.seq & 1))

            # S04：落盘 ≠ 生效。状态帧里的 config_seq 报的是**正在跑**的那份，
            # 只有模拟"下电重上电"之后才换成新 seq —— 这正是上位机要抓的两次上电语义。
            self.pending_seq = self.seq
            if self.reboot_delay > 0:
                self.reboot_at = time.monotonic() + self.reboot_delay
                self.log("配置已落盘，%.1f 秒后模拟重新上电（届时 seq=%d 生效）"
                         % (self.reboot_delay, self.pending_seq))

    # ---- S04：0x14 状态帧 ----
    def on_status_request(self, frame):
        payload = frame["payload"]
        mode = payload[0] if len(payload) >= 1 else 0
        self.req_count += 1
        if mode == 1:
            self.status_on = True
            self.next_status = time.monotonic()
        elif mode == 2:
            self.status_on = False
        # mode 0 / 空负载：只回这一次
        self.send_status()
        self.log("0x14 请求 mode=%d → 回状态（boot=%d，生效 seq=%d，断点 5/%d）"
                 % (mode, self.boot_seq, self.active_seq, self.bp_limit))

    def send_status(self):
        self.status_count += 1
        self.send(build_dbg_status_frame(
            self.cpu_id,
            state=DBG_STATE_RUN,
            flags=DBG_FLAG_CONFIG_VALID | DBG_FLAG_GO_ACTIVE,
            go_state=1,
            bp_used=min(5, self.bp_limit),
            bp_limit=self.bp_limit,
            boot_seq=self.boot_seq,
            config_seq=self.active_seq,
            cycle_counter=self.cycle,
            tx_drop=self.tx_drop))

    def tick(self, now):
        """每轮主循环调一次：模拟重启 + 周期上报"""
        if self.reboot_at > 0 and now >= self.reboot_at:
            self.reboot_at = 0.0
            self.boot_seq += 1
            self.active_seq = self.pending_seq
            self.cycle = 0
            self.log("** 模拟重新上电 ** boot_seq=%d，生效配置 seq=%d"
                     % (self.boot_seq, self.active_seq))
            if self.status_on:
                self.send_status()

        if self.status_on and self.status_period > 0 and now >= self.next_status:
            self.next_status = now + self.status_period
            self.send_status()



def selftest():
    print("== 假目标机 编码/解码自检 ==")
    fails = []
    counter = [0]

    def check(ok, what):
        counter[0] += 1
        print("   [%s] %s" % ("OK" if ok else "FAIL", what))
        if not ok:
            fails.append(what)

    # 1) 命令帧往返（模拟上位机发的 0x12）
    ack = build_cfg_ack(3, CFG_ACK_OK, 7, 0x12345678)
    f = parse_cmd_frame(ack)
    check(f is not None, "CfgAck 帧可被自身的解析器接受")
    check(f and f["cmd"] == CMD_CFG_ACK and f["cpu"] == 3, "cmd/cpu 正确")
    check(len(ack) == CMD_FRAME_FIXED + CFG_ACK_LEN, "帧长 = 26 + 12")
    check(f and struct.unpack(">HBBHIH", f["payload"])[0] == CFG_ACK_MAGIC, "ack magic 0x4B41")
    check(f and struct.unpack(">HBBHIH", f["payload"])[3] == 7, "fragIdx 回显")
    check(f and struct.unpack(">HBBHIH", f["payload"])[5] == 0, "ack crc 字段为 0")

    # 2) 校验和：改一个字节必须被拒
    bad = bytearray(ack)
    bad[CMD_FRAME_FIXED] ^= 0xFF
    check(parse_cmd_frame(bytes(bad)) is None, "负载被改 → 校验失败（不误收）")
    bad2 = bytearray(ack)
    bad2[-1] ^= 0xFF
    check(parse_cmd_frame(bytes(bad2)) is None, "帧尾被改 → 被拒")

    # 3) 回传帧往返
    tx = build_tx_frame(0x1234, 0, 0x80, make_slots(0, 12345))
    t = parse_tx_frame(tx)
    check(t is not None, "回传帧可被自身解析")
    check(t and t["seq"] == 0x1234 and t["group"] == 0 and t["flags"] == 0x80, "seq/group/flags 正确")
    check(t and len(t["payload"]) == SLOTS_PER_PKT * SLOT_BYTES, "14 槽 × 4B")
    check(t and struct.unpack(">I", t["payload"][:4])[0] == 12345, "槽 0 = 计数")
    check(t and len(tx) == 6 + SLOTS_PER_PKT * SLOT_BYTES + 2, "帧长 = 6 + 56 + 2")

    # 4) 配置块里取 seq
    blob = bytearray(64)
    blob[0:4] = b"WKC1"
    struct.pack_into(">I", blob, CFG_SEQ_OFFSET, 0xDEADBEEF)
    check(struct.unpack(">I", bytes(blob[CFG_SEQ_OFFSET:CFG_SEQ_OFFSET + 4]))[0] == 0xDEADBEEF,
          "config_seq 取自偏移 8")

    # 5) 方向位：下发帧是 0x33AA，回复帧是 0x44AA（工具早期版本在这里踩过坑）
    down = build_cmd_frame(CMD_CFG_DOWNLOAD, 0, 0, 1, 0, b"x" * 16, head=HEAD_CMD_REQ)
    check(struct.unpack(">H", down[:2])[0] == HEAD_CMD_REQ, "下发帧头 = 0x33AA")
    check(struct.unpack(">H", ack[:2])[0] == HEAD_CMD_ACK, "回复帧头 = 0x44AA")
    check(parse_cmd_frame(down)["head"] == HEAD_CMD_REQ, "下发帧可被解析且方向正确")

    # 6) S04：0x14 状态帧
    check(crc16_ccitt(b"123456789") == 0x29B1, "CRC16 参考向量 \"123456789\" -> 0x29B1")

    st_payload = build_dbg_status(2, boot_seq=17, config_seq=0x0001A2B3,
                                  cycle_counter=123456, tx_drop=3)
    check(len(st_payload) == DBG_STATUS_LEN, "状态负载 29 字节")
    check(struct.unpack(">H", st_payload[:2])[0] == DBG_STATUS_MAGIC, "magic 0x4453")
    check(st_payload[3] == 2, "cpu_id = 2")
    check(struct.unpack(">I", st_payload[13:17])[0] == 17, "boot_seq 在偏移 13")
    check(struct.unpack(">I", st_payload[17:21])[0] == 0x0001A2B3, "config_seq 在偏移 17")
    check(struct.unpack(">H", st_payload[27:29])[0] == crc16_ccitt(st_payload[:27]),
          "crc 覆盖前 27 字节")

    st_frame = build_dbg_status_frame(2, boot_seq=17)
    fs = parse_cmd_frame(st_frame)
    check(fs is not None and fs["cmd"] == CMD_DEBUG_STATUS, "0x14 帧可被自身解析")
    check(fs and fs["pkt_total"] == 1 and fs["pkt_no"] == 0, "包号 0 / 总包数 1")
    check(fs and len(st_frame) == CMD_FRAME_FIXED + DBG_STATUS_LEN, "帧长 = 26 + 29")

    print("\n结果：%d 项通过 / %d 项失败" % (counter[0] - len(fails), len(fails)))
    return 0 if not fails else 1


def dryrun():
    print("== 0x13 CfgAck（38 字节）==")
    print(build_cfg_ack(0, CFG_ACK_OK, 2, 1).hex(" "))
    print("\n== 周期回传帧（64 字节：6 头 + 56 槽 + 2 校验）==")
    print(build_tx_frame(1, 0, 0x01, make_slots(0, 5)).hex(" "))
    print("\n== 0x14 调试状态帧（55 字节：26 帧开销 + 29 负载）==")
    print("   与 U40 §九 的示例帧同参数，可直接对拍（期望 CRC 0xAB47 / 异或 0x56）")
    print(build_dbg_status_frame(2, flags=DBG_FLAG_CONFIG_VALID,
                                 boot_seq=17, config_seq=0x0001A2B3,
                                 cycle_counter=123456, tx_drop=3).hex(" "))
    return 0


def main():
    ap = argparse.ArgumentParser(description="假目标机（UDP 组播），S17 无实机走查用")
    ap.add_argument("--cpu", default="0-5", help="CPU 号范围，如 0 或 0-5（默认 0-5）")
    ap.add_argument("--group", default=GROUP_ADDR)
    ap.add_argument("--port-base", type=int, default=PORT_BASE)
    ap.add_argument("--groups", type=int, default=1, help="回传几个组（默认 1）")
    ap.add_argument("--period-ms", type=int, default=10)
    ap.add_argument("--drop-every", type=int, default=0, help="每 N 帧丢 1 帧（0=不丢）")
    ap.add_argument("--stop-after", type=float, default=0, help="N 秒后停止发数据但继续运行（0=不停）")
    ap.add_argument("--duration", type=float, default=0, help="N 秒后直接退出（自动化用，0=不退出）")
    ap.add_argument("--no-download-ack", action="store_true", help="不响应配置下发")
    ap.add_argument("--boot-seq", type=int, default=1, help="初始上电序号（0x14 状态帧用，默认 1）")
    ap.add_argument("--bp-limit", type=int, default=8, help="可用断点数 m（0x14 用；255=不适用（插桩））")
    ap.add_argument("--status-period", type=float, default=1.0,
                    help="状态帧周期秒（0=只在被查询时回），默认 1.0")
    ap.add_argument("--reboot-after-download", type=float, default=0,
                    help="配置落盘后 N 秒模拟\"下电重上电\"，用于验\"已生效\"；0=不模拟")
    ap.add_argument("--selftest", action="store_true")
    ap.add_argument("--dryrun", action="store_true")
    ap.add_argument("--quiet", action="store_true")
    args = ap.parse_args()

    if args.selftest:
        return selftest()
    if args.dryrun:
        return dryrun()

    if "-" in args.cpu:
        lo, hi = args.cpu.split("-")
        cpus = list(range(int(lo), int(hi) + 1))
    else:
        cpus = [int(args.cpu)]

    nodes = [FakeCpu(c, args.group, args.port_base, not args.quiet, not args.no_download_ack,
                     boot_seq=args.boot_seq, bp_limit=args.bp_limit,
                     status_period=args.status_period,
                     reboot_after_download=args.reboot_after_download)
             for c in cpus]
    print("假目标机已启动：CPU %s，组播 %s:%d~%d，组数 %d，周期 %dms"
          % (args.cpu, args.group, args.port_base + cpus[0], args.port_base + cpus[-1],
             args.groups, args.period_ms))
    print("0x14 状态帧：boot_seq=%d，断点上限=%d，上报周期=%.1fs%s"
          % (args.boot_seq, args.bp_limit, args.status_period,
             ("，落盘后 %.1fs 模拟重启" % args.reboot_after_download)
             if args.reboot_after_download > 0 else "，不模拟重启"))
    print("提示：上位机侧需要先「下发配置」成功，否则它没有组表，回传帧会被判 badGroup。")
    print("Ctrl+C 退出。\n")

    period = args.period_ms / 1000.0
    start = time.monotonic()
    next_send = start
    next_beat = start + 2.0
    tick = 0
    sent = 0
    dropped = 0

    try:
        while True:
            now = time.monotonic()
            for node in nodes:
                node.poll()
                node.tick(now)

            # 心跳：一眼看出"有没有作用"（默认 2 秒一行；--quiet 关掉）
            if not args.quiet and now >= next_beat:
                next_beat = now + 2.0
                req = sum(n.req_count for n in nodes)
                sts = sum(n.status_count for n in nodes)
                frags = sum(n.frag_count for n in nodes)
                tail = ""
                if req == 0:
                    tail = "  ← 上位机还没发过 0x14 请求（没起线程 / 端口不通 / 工具是旧版本）"
                print("[心跳 %4.0fs] 数据 %d 帧 | 配置片 %d | 0x14 请求 %d | 状态帧 %d%s"
                      % (now - start, sent, frags, req, sts, tail))

            if now - start >= args.stop_after > 0:
                time.sleep(0.2)
                continue

            if args.duration > 0 and now - start >= args.duration:
                print("\n到时退出：共发 %d 帧，丢 %d 帧（每 CPU pktSeq=%d，config_seq=%d）"
                      % (sent, dropped, nodes[0].tx_seq, nodes[0].seq))
                return 0

            if now >= next_send:
                next_send += period
                tick += 1
                for node in nodes:
                    node.cycle += 1          # 上电起算的控制周期数（0x14 状态帧用）
                    for g in range(args.groups):
                        # 包号先推进再决定发不发：丢包时要留出"空号"，上位机才能测到缺口
                        node.tx_seq += 1
                        if args.drop_every and (tick % args.drop_every == 0):
                            dropped += 1
                            continue
                        flags = (node.seq & 1) << 7
                        node.send(build_tx_frame(node.tx_seq, g, flags, make_slots(g, tick)))
                        sent += 1
                if tick % 500 == 0:
                    first = nodes[0]
                    print("已发 %d 帧，组播 %s，CPU%d pktSeq=%d，config_seq=%d%s"
                          % (sent, args.group, first.cpu_id, first.tx_seq, first.seq,
                             ("，丢 %d" % dropped) if dropped else ""))
    except KeyboardInterrupt:
        print("\n退出：共发 %d 帧，丢 %d 帧" % (sent, dropped))
        return 0


if __name__ == "__main__":
    sys.exit(main())
