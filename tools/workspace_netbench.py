#!/usr/bin/env python3
"""Independent TCP benchmark and optional LAN-only Workspace TCP relay."""
import argparse
import ipaddress
import json
import socket
import socketserver
import statistics
import struct
import sys
import threading
import time

PORT = 7261

def read_exact(sock, n):
    out = bytearray()
    while len(out) < n:
        part = sock.recv(n - len(out))
        if not part:
            raise ConnectionError("unexpected EOF")
        out.extend(part)
    return bytes(out)

def pace(start, count, mbps):
    if mbps > 0:
        time.sleep(max(0, start + count * 8 / (mbps * 1e6) - time.monotonic()))

def bench(host, size, cap, port=PORT):
    with socket.create_connection((host, port), timeout=10) as sock:
        sock.settimeout(25)
        sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        header = struct.pack(">4sI", b"PLB1", size)
        sock.sendall(header)
        if read_exact(sock, 8) != header:
            raise ValueError("protocol mismatch")
        rtts = []
        for i in range(10):
            start = time.monotonic()
            sock.sendall(bytes([i]))
            if read_exact(sock, 1) != bytes([i]):
                raise ValueError("echo mismatch")
            rtts.append((time.monotonic() - start) * 1000)
        print(f"Handshake OK; RTT median {statistics.median(rtts):.2f} ms; sending {size} bytes",file=sys.stderr,flush=True)
        start = time.monotonic()
        sent = 0
        while sent < size:
            data = b"\x5a" * min(4096, size - sent)
            pace(start, sent + len(data), cap)
            sock.sendall(data)
            sent += len(data)
            if sent % 65536 == 0 or sent == size:
                print(f"PC queued {sent}/{size} bytes",file=sys.stderr,flush=True)
        print("Waiting for panel RX acknowledgment",file=sys.stderr,flush=True)
        if read_exact(sock, 1) != b"D":
            raise ValueError("download acknowledgment missing")
        down = size * 8 / ((time.monotonic() - start) * 1e6)
        start = time.monotonic()
        print("RX acknowledged; starting upload",file=sys.stderr,flush=True)
        sock.sendall(b"U")
        received = 0
        while received < size:
            data = read_exact(sock, min(4096, size - received))
            if data != b"\x5a" * len(data):
                raise ValueError("upload data mismatch")
            received += len(data)
            pace(start, received, cap)
        up = size * 8 / ((time.monotonic() - start) * 1e6)
        sock.sendall(b"A")
    return {"panel":host,"bytes_each_direction":size,"cap_mbps":cap,
            "rtt_median_ms":round(statistics.median(rtts),3),
            "rtt_max_ms":round(max(rtts),3),"download_mbps":round(down,3),
            "upload_mbps":round(up,3)}

class Relay(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True

class RelayHandler(socketserver.BaseRequestHandler):
    def handle(self):
        srv = self.server
        if not srv.slots.acquire(blocking=False):
            return
        try:
            with socket.create_connection(srv.target, timeout=10) as upstream:
                self.request.settimeout(120)
                upstream.settimeout(120)
                def pump(src, dst, direction):
                    count = 0
                    start = time.monotonic()
                    next_send = start
                    try:
                        while True:
                            data = src.recv(4096)
                            if not data:
                                break
                            # No accumulation of unlimited rate credit during idle.
                            next_send = max(time.monotonic(), next_send) + len(data)*8/(srv.cap*1e6)
                            time.sleep(max(0,next_send-time.monotonic()))
                            dst.sendall(data)
                            count += len(data)
                    except OSError:
                        pass
                    finally:
                        try:
                            dst.shutdown(socket.SHUT_WR)
                        except OSError:
                            pass
                        print(f"{direction}: {count} bytes in {time.monotonic()-start:.2f} s",flush=True)
                t=threading.Thread(target=pump,args=(self.request,upstream,"panel -> backend"),daemon=True)
                t.start()
                pump(upstream,self.request,"backend -> panel")
                t.join()
        finally:
            srv.slots.release()

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    b = sub.add_parser("bench")
    b.add_argument("panel")
    b.add_argument("--native",action="store_true",help="native firmware TCP 7262 (SD marker required)")
    sizes=b.add_mutually_exclusive_group()
    sizes.add_argument("--mib",type=int,choices=(1,4))
    sizes.add_argument("--kib",type=int,choices=(16,64,256))
    b.add_argument("--cap",type=float,default=0,help="Mbps, 0 = unlimited")
    p = sub.add_parser("relay")
    p.add_argument("--bind",required=True,help="explicit trusted LAN IPv4")
    p.add_argument("--port",type=int,default=5901)
    p.add_argument("--target",required=True)
    p.add_argument("--target-port",type=int,default=5900)
    p.add_argument("--cap",type=float,default=1.5)
    args = parser.parse_args()
    if args.command=="bench":
        if not 0 <= args.cap <= 1000 or 0 < args.cap < 0.6:
            parser.error("cap must be 0 or 0.6..1000")
        size=args.kib*1024 if args.kib else (args.mib or 4)*1024*1024
        try:
            print(json.dumps(bench(args.panel,size,args.cap,7262 if args.native else PORT),indent=2))
        except (OSError,ValueError) as exc:
            print(f"Test failed: {exc}. Photograph panel counters / error before retry.",file=sys.stderr)
            raise SystemExit(1)
    else:
        addr=ipaddress.ip_address(args.bind)
        if addr.version!=4 or not addr.is_private or addr.is_unspecified or addr.is_loopback or not 0.1<=args.cap<=1000:
            parser.error("use an explicit private LAN address and cap 0.1..1000")
        with Relay((args.bind,args.port),RelayHandler) as srv:
            srv.target=(args.target,args.target_port)
            srv.cap=args.cap
            srv.slots=threading.BoundedSemaphore(2)
            print(f"LAN relay {args.bind}:{args.port} -> {srv.target}, {srv.cap} Mbps per direction; no added authentication",flush=True)
            srv.serve_forever()

if __name__=="__main__":
    main()
