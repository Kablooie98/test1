#!/usr/bin/env python3
"""
Windows 11 TCP Markdown File Server for C64-MD (VICE SwiftLink RS-232 over TCP)
Listens on 127.0.0.1:25232 and serves .md files to/from the emulated C64.
"""
import argparse
import os
import socket
import struct
from pathlib import Path

CMD_PING = 0x01
CMD_LIST = 0x02
CMD_GET  = 0x03
CMD_PUT  = 0x04

ACK_BYTE = 0x06
NAK_BYTE = 0x15


def recv_exact(conn: socket.socket, count: int) -> bytes:
    buf = bytearray()
    while len(buf) < count:
        chunk = conn.recv(count - len(buf))
        if not chunk:
            raise ConnectionError("Socket closed")
        buf.extend(chunk)
    return bytes(buf)


import time

def send_with_ack(conn: socket.socket, data: bytes) -> bool:
    for b in data:
        conn.sendall(bytes([b]))
        ack = recv_exact(conn, 1)
        if ack[0] != ACK_BYTE:
            return False
    return True


def handle_client(conn: socket.socket, shared_dir: Path):
    conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    conn.settimeout(300.0)
    while True:
        b1 = recv_exact(conn, 1)
        if b1 != b"M":
            continue
        b2 = recv_exact(conn, 1)
        if b2 != b"D":
            continue

        cmd, name_len = struct.unpack("BB", recv_exact(conn, 2))
        filename = recv_exact(conn, name_len).decode("ascii", errors="replace") if name_len > 0 else ""

        if cmd == CMD_PING:
            print("[PING] C64 pinged -> replying ACK")
            conn.sendall(bytes([ACK_BYTE]))

        elif cmd == CMD_LIST:
            files = sorted(
                f.name for f in shared_dir.iterdir()
                if f.is_file() and f.suffix.lower() in (".md", ".txt", ".markdown")
            )[:18]
            print(f"[LIST] Sending {len(files)} filenames to C64")
            if not send_with_ack(conn, bytes([ACK_BYTE, len(files)])):
                continue
            for fname in files:
                raw = fname.encode("ascii", errors="replace")[:46]
                if not send_with_ack(conn, bytes([len(raw)]) + raw):
                    break

        elif cmd == CMD_GET:
            safe_name = os.path.basename(filename.strip()) or "welcome.md"
            target = shared_dir / safe_name
            if not target.is_file() and not safe_name.lower().endswith(".md"):
                try_md = shared_dir / (safe_name + ".md")
                if try_md.is_file():
                    safe_name = safe_name + ".md"
                    target = try_md
            if not target.is_file():
                print(f"[GET] Not found: {safe_name}")
                conn.sendall(bytes([NAK_BYTE]))
                continue

            content = target.read_text(encoding="utf-8", errors="replace").replace("\r\n", "\n").replace("\r", "\n")
            for k, v in (("\u2022", "*"), ("\u00b0", " deg"), ("\u2014", "--"), ("\u2013", "-"),
                         ("\u2018", "'"), ("\u2019", "'"), ("\u201c", '"'), ("\u201d", '"'), ("\u2026", "...")):
                content = content.replace(k, v)
            lines = []
            for raw_line in content.split("\n"):
                s = raw_line
                while len(s) > 254:
                    cut = s.rfind(" ", 0, 250)
                    if cut <= 0:
                        cut = 250
                    lines.append(s[:cut])
                    s = s[cut:].lstrip(" ")
                lines.append(s)
                if len(lines) >= 2048:
                    break

            print(f"[GET] Streaming '{safe_name}' ({len(lines)} lines) to C64 REU...")
            if not send_with_ack(conn, struct.pack("<BH", ACK_BYTE, len(lines))):
                continue

            for line in lines:
                raw = line.encode("ascii", errors="replace")[:254]
                csum = len(raw)
                for b in raw:
                    csum ^= b
                pkt = bytes([len(raw)]) + raw + bytes([csum])
                for _attempt in range(5):
                    conn.sendall(pkt)
                    resp = recv_exact(conn, 1)
                    if resp[0] == ACK_BYTE:
                        break
                    time.sleep(0.005)
                else:
                    break
            print(f"[GET] Finished '{safe_name}'.")

        elif cmd == CMD_PUT:
            safe_name = os.path.basename(filename.strip()) or "untitled.md"
            target = shared_dir / safe_name
            conn.sendall(bytes([ACK_BYTE]))
            (total_lines,) = struct.unpack("<H", recv_exact(conn, 2))
            conn.sendall(bytes([ACK_BYTE]))

            out_lines = []
            for _ in range(total_lines):
                (llen,) = struct.unpack("B", recv_exact(conn, 1))
                raw = recv_exact(conn, llen) if llen > 0 else b""
                _csum = recv_exact(conn, 1)
                out_lines.append(raw.decode("ascii", errors="replace"))
                conn.sendall(bytes([ACK_BYTE]))

            target.write_text("\n".join(out_lines) + "\n", encoding="utf-8", newline="\n")
            print(f"[PUT] Saved '{target}' ({len(out_lines)} lines)")


def main():
    parser = argparse.ArgumentParser(description="C64-MD TCP Markdown Server")
    parser.add_argument("--dir", default=str(Path(__file__).parent / "sample_docs"), help="Shared Markdown folder")
    parser.add_argument("--port", type=int, default=25232, help="TCP port for VICE RS-232")
    args = parser.parse_args()

    shared_dir = Path(args.dir).resolve()
    shared_dir.mkdir(parents=True, exist_ok=True)
    print(f"C64-MD Server listening on 127.0.0.1:{args.port} (Dir: {shared_dir})")

    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as srv:
        srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        srv.bind(("127.0.0.1", args.port))
        srv.listen(1)
        while True:
            conn, addr = srv.accept()
            print(f"[SERVER] VICE connected from {addr}")
            try:
                with conn:
                    handle_client(conn, shared_dir)
            except Exception as exc:
                print(f"[SERVER] Disconnected: {exc}")


if __name__ == "__main__":
    main()
