#!/usr/bin/env python3
"""通过 Wi-Fi 和板子说话（单 USB 口板子的口插在 NS2 上时，只能这样看日志）。只用标准库，用 python3 -I 运行。

  netctl.py find                 等板子的广播，打印它的 IP 和模式
  netctl.py log [--ip IP]        订阅日志并实时打印（开机以来缓冲里的会先补出来），Ctrl-C 退出
  netctl.py status|reboot|dl|mode-hori|mode-pro [--ip IP]
                                 dl = 重启进下载模式（原生口变成 /dev/cu.usbmodem*，可以直接刷）
没给 --ip 就先等广播找板子（板子每 2 秒广播一次 "ns2pad <ip> <模式>"）。
"""
import argparse
import socket
import sys
import time

PORT = 26762


def find(timeout=8.0):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    if hasattr(socket, "SO_REUSEPORT"):
        s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEPORT, 1)
    s.bind(("", PORT))
    s.settimeout(0.5)
    end = time.time() + timeout
    try:
        while time.time() < end:
            try:
                data, addr = s.recvfrom(256)
            except socket.timeout:
                continue
            parts = data.decode(errors="replace").split()
            if len(parts) >= 2 and parts[0] == "ns2pad":
                return addr[0], (parts[2] if len(parts) > 2 else "?")
    finally:
        s.close()
    return None, None


def need_ip(args):
    if args.ip:
        return args.ip
    print(f"等板子广播（UDP {PORT}）……", file=sys.stderr, flush=True)
    ip, mode = find()
    if not ip:
        sys.exit("❌ 8 秒内没收到板子广播：板子没连上 Wi-Fi，或者和这台 Mac 不在同一个网段（那就用 --ip）")
    print(f"板子在 {ip}（{mode} 模式）", file=sys.stderr, flush=True)
    return ip


def cmd(ip, text, wait=1.5):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.settimeout(wait)
    s.sendto(text.encode(), (ip, PORT))
    try:
        data, _ = s.recvfrom(2048)
        return data.decode(errors="replace").rstrip()
    except socket.timeout:
        return None
    finally:
        s.close()


def log(ip):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.settimeout(0.5)
    last = 0.0
    quiet_since = time.time()
    while True:
        if time.time() - last > 5:
            s.sendto(b"log", (ip, PORT))
            last = time.time()
        try:
            data, _ = s.recvfrom(4096)
        except socket.timeout:
            if time.time() - quiet_since > 20:
                print("（20 秒没收到日志：板子可能重启了或断了 Wi-Fi，继续等）", file=sys.stderr, flush=True)
                quiet_since = time.time()
            continue
        quiet_since = time.time()
        sys.stdout.write(data.decode(errors="replace"))
        sys.stdout.flush()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("what", choices=["find", "log", "status", "reboot", "dl", "mode-hori", "mode-pro"])
    ap.add_argument("--ip")
    a = ap.parse_args()
    if a.what == "find":
        ip, mode = find()
        if not ip:
            sys.exit("❌ 没找到")
        print(ip, mode)
        return
    ip = need_ip(a)
    if a.what == "log":
        try:
            log(ip)
        except KeyboardInterrupt:
            pass
        return
    text = {"mode-hori": "mode hori", "mode-pro": "mode pro"}.get(a.what, a.what)
    r = cmd(ip, text)
    if r is None:
        sys.exit(f"❌ {ip} 没回应")
    print(r)


if __name__ == "__main__":
    main()
