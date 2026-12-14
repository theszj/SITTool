"""0x14 端到端环回：假目标机 ↔ 伪上位机（同机 UDP 组播，SO_REUSEADDR 共用端口）"""
import socket
import struct
import subprocess
import sys
import time

GROUP = "225.0.1.7"
PORT = 20001
HEAD_ACK = 0x44AA
TAIL = 0x55AA


def xor_cs(data):
    v = 0
    for b in data:
        v ^= b
    return v


def build_request(cmd, cpu, payload):
    body = (struct.pack(">I", 26 + len(payload)) + bytes([cmd, cpu])
            + struct.pack(">III", 0, 1, 0) + payload)
    frame = struct.pack(">H", 0x33AA) + body + struct.pack(">I", xor_cs(payload)) + struct.pack(">H", TAIL)
    return frame


sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
sock.bind(("", PORT))
mreq = socket.inet_aton(GROUP) + socket.inet_aton("0.0.0.0")
sock.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP, mreq)
sock.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_TTL, 1)
sock.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_LOOP, 1)
sock.settimeout(0.3)

proc = subprocess.Popen([sys.executable, "fake_target.py", "--cpu", "0", "--quiet",
                         "--boot-seq", "17"],
                        cwd=".", stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
time.sleep(1.2)

try:
    sock.sendto(build_request(0x14, 0, bytes([1])), (GROUP, PORT))

    got = None
    deadline = time.time() + 3.0
    while time.time() < deadline:
        try:
            data, _ = sock.recvfrom(4096)
        except socket.timeout:
            continue
        if len(data) < 26 or struct.unpack(">H", data[:2])[0] != HEAD_ACK:
            continue
        if data[6] != 0x14:
            continue
        got = data
        break

    if got is None:
        print("FAIL：没有收到 0x14 回复")
        sys.exit(1)

    payload = got[20:len(got) - 6]
    magic, ver, cpu, state, flags, go, bp_used, bp_limit = struct.unpack(">HBBBBBBB", payload[:9])
    boot_seq = struct.unpack(">I", payload[13:17])[0]
    print("收到 0x14：len=%d magic=0x%04X ver=%d cpu=%d state=%d flags=0x%02X go=%d bp=%d/%d boot=%d"
          % (len(got), magic, ver, cpu, state, flags, go, bp_used, bp_limit, boot_seq))
    ok = (len(got) == 55 and magic == 0x4453 and ver == 1 and cpu == 0 and boot_seq == 17)
    print("RESULT:", "OK" if ok else "MISMATCH")
    sys.exit(0 if ok else 1)
finally:
    proc.terminate()
    try:
        proc.wait(timeout=2)
    except Exception:
        proc.kill()
