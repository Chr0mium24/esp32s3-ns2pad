#!/usr/bin/env python3
"""DSU 小工具（只用标准库）：

  probe  <host> [port]        当 DSU 客户端订阅 slot 0，打印按键/摇杆，确认 pad2dsu 从这台机器能连上
  fake   [--bind IP] [port]   假 DSU 服务端：不用手柄，循环按 A → B → 十字键 → 推摇杆，打印收到的震动包。
                              用来单独测「ESP32 ↔ NS2」这一段
  relay  <upstream_host> [--bind IP] [port]
                              DSU 中继：ESP32 连这台机器，这台再转给 upstream（比如 m5 的局域网 → m3 的 Tailscale IP）。
                              上下行都转（含 0x100003 震动）

跑法：python3 -I tools/dsu_tool.py probe 192.168.1.100
"""
import socket
import struct
import sys
import time
import zlib

PORT = 26760
MSG_DATA, MSG_RUMBLE = 0x100002, 0x100003


def frame(magic: bytes, msg_type: int, payload: bytes, sender: int = 0x4E533250) -> bytes:
    body = struct.pack("<I", msg_type) + payload
    hdr = magic + struct.pack("<HHII", 1001, len(body), 0, sender)
    pkt = bytearray(hdr + body)
    struct.pack_into("<I", pkt, 8, zlib.crc32(pkt) & 0xFFFFFFFF)
    return bytes(pkt)


def data_request(slot=0):
    return frame(b"DSUC", MSG_DATA, bytes([1, slot]) + bytes(6))


def sample(n, b1=0, b2=0, sticks=(128, 128, 128, 128), acc=(0.0, 0.0, -1.0), gyro=(0.0, 0.0, 0.0)):
    p = bytearray(80)
    p[0:4] = bytes([0, 2, 2, 1])
    p[4:10] = bytes([0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x02])
    p[10], p[11] = 5, 1
    struct.pack_into("<I", p, 12, n)
    p[16], p[17] = b1, b2
    p[20:24] = bytes(sticks)
    struct.pack_into("<Q", p, 48, int(time.time() * 1e6))
    struct.pack_into("<3f", p, 56, *acc)
    struct.pack_into("<3f", p, 68, *gyro)
    return frame(b"DSUS", MSG_DATA, bytes(p))


B1 = ["Share/-", "L3", "R3", "Options/+", "↑", "→", "↓", "←"]
B2 = ["ZL", "ZR", "L", "R", "X(△)", "A(○)", "B(×)", "Y(□)"]


def describe(pkt: bytes) -> str:
    if len(pkt) < 100 or pkt[:4] != b"DSUS" or struct.unpack_from("<I", pkt, 16)[0] != MSG_DATA:
        return f"其它包 {len(pkt)} 字节"
    d = pkt[20:]
    keys = [n for i, n in enumerate(B1) if d[16] >> i & 1] + [n for i, n in enumerate(B2) if d[17] >> i & 1]
    acc = struct.unpack_from("<3f", d, 56)
    return f"#{struct.unpack_from('<I', d, 12)[0]} 键={' '.join(keys) or '-'} 摇杆={tuple(d[20:24])} acc={tuple(round(a, 2) for a in acc)}"


def describe_rumble(pkt: bytes) -> str:
    li, ls, ri, rs = struct.unpack_from("<4f", pkt, 28)
    return f"震动 L={li:.2f}/{ls:.2f} R={ri:.2f}/{rs:.2f}"


def probe(host, port):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.settimeout(0.2)
    last_req, last_print, count = 0.0, 0.0, 0
    print(f"订阅 {host}:{port} slot 0（Ctrl-C 退出）")
    while True:
        now = time.time()
        if now - last_req > 1:
            s.sendto(data_request(), (host, port))
            last_req = now
        try:
            pkt, _ = s.recvfrom(2048)
        except socket.timeout:
            if count == 0 and now - last_print > 2:
                print("……没收到：pad2dsu 是否用 --bind <局域网 IP> 启动？防火墙？")
                last_print = now
            continue
        count += 1
        if now - last_print > 0.25:
            print(f"[{count}] {describe(pkt)}")
            last_print = now


def fake(bind, port):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind((bind, port))
    s.settimeout(0.008)
    subs = {}
    n = 0
    # 每步 1 秒：A、B、X、Y、十字上、左摇杆推右、右摇杆推上、L+R、松开
    steps = [(0, 0x20, (128,) * 4, "A"), (0, 0x40, (128,) * 4, "B"), (0, 0x10, (128,) * 4, "X"), (0, 0x80, (128,) * 4, "Y"),
             (0x10, 0, (128,) * 4, "十字上"), (0, 0, (255, 128, 128, 128), "左摇杆 → 右"), (0, 0, (128, 128, 128, 255), "右摇杆 → 上"),
             (0, 0x0C, (128,) * 4, "L+R"), (0, 0, (128,) * 4, "松开")]
    print(f"假 DSU 服务端 {bind}:{port}：循环 {' → '.join(x[3] for x in steps)}")
    last_step = -1
    while True:
        try:
            pkt, addr = s.recvfrom(2048)
            t = struct.unpack_from("<I", pkt, 16)[0] if len(pkt) >= 20 else 0
            if t == MSG_DATA:
                if addr not in subs:
                    print(f"新订阅者 {addr}")
                subs[addr] = time.time()
            elif t == MSG_RUMBLE and len(pkt) >= 44:
                print(f"← {addr} {describe_rumble(pkt)}")
        except socket.timeout:
            pass
        now = time.time()
        for a in [a for a, t in subs.items() if now - t > 10]:
            del subs[a]
        k = int(now) % len(steps)
        b1, b2, st, name = steps[k]
        if k != last_step and subs:
            print(f"→ {name}")
            last_step = k
        n += 1
        out = sample(n, b1, b2, st)
        for a in subs:
            s.sendto(out, a)


def relay(upstream, bind, port):
    # 下游（ESP32 们）→ 本机 port → upstream:26760；每个下游一个上游 socket，回包原路送回
    import select
    down = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    down.bind((bind, port))
    ups = {}  # 下游地址 → 上游 socket
    print(f"DSU 中继 {bind}:{port} → {upstream}:{PORT}")
    while True:
        socks = [down] + list(ups.values())
        r, _, _ = select.select(socks, [], [], 1.0)
        for s in r:
            pkt, addr = s.recvfrom(2048)
            if s is down:
                u = ups.get(addr)
                if u is None:
                    u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
                    ups[addr] = u
                    print(f"新下游 {addr}")
                u.sendto(pkt, (upstream, PORT))
            else:
                for a, u in ups.items():
                    if u is s:
                        down.sendto(pkt, a)


def main(argv):
    if len(argv) < 2 or argv[1] not in ("probe", "fake", "relay"):
        print(__doc__)
        return 2
    cmd, rest = argv[1], argv[2:]
    bind = "0.0.0.0"
    if "--bind" in rest:
        i = rest.index("--bind")
        bind = rest[i + 1]
        del rest[i:i + 2]
    if cmd == "probe":
        probe(rest[0], int(rest[1]) if len(rest) > 1 else PORT)
    elif cmd == "fake":
        fake(bind, int(rest[0]) if rest else PORT)
    else:
        relay(rest[0], bind, int(rest[1]) if len(rest) > 1 else PORT)
    return 0


if __name__ == "__main__":
    sys.stdout.reconfigure(line_buffering=True)
    try:
        sys.exit(main(sys.argv))
    except (KeyboardInterrupt, BrokenPipeError):
        pass
