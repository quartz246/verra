#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""watch.py - keep QNX message watches running on the live hub from a script (no browser), so the run log gets
`brain watch` / `cell watch` lines for the film's focus drawer.

    python3 -I hub/tools/watch.py --hub http://127.0.0.1:9600 --robot 3 --cell 1 --seconds 900

How it works (the hub's normal viewer path, nothing special): for each robot/cell it opens one live stream
(GET api/stream), reads its viewer id ("cid") from the first snapshot, and POSTs api/focus {cid, robot|cell}
with the hub's own Origin. While the stream stays open the hub keeps that watch alive (it re-asks the brain every
20 s) and logs every watch command as an op cmd line. At most 4 watches run at once across all viewers.
Python 3 standard library only.
"""
import argparse, json, socket, threading, time
from urllib.parse import urlsplit

ap = argparse.ArgumentParser()
ap.add_argument("--hub", default="http://127.0.0.1:9600")
ap.add_argument("--robot", type=int, action="append", default=[])
ap.add_argument("--cell", type=int, action="append", default=[])
ap.add_argument("--seconds", type=float, default=600)
A = ap.parse_args()
u = urlsplit(A.hub); HOST, PORT = u.hostname, u.port or 80; ORIGIN = "%s://%s:%d" % (u.scheme, HOST, PORT)


def watch(kind, ident):
    s = socket.create_connection((HOST, PORT), timeout=30)
    s.sendall(("GET /api/stream HTTP/1.1\r\nHost: %s:%d\r\nAccept: text/event-stream\r\n\r\n" % (HOST, PORT)).encode())
    buf = b""
    while b'"cid":"' not in buf:
        chunk = s.recv(65536)
        if not chunk:
            print("stream closed before the snapshot"); return
        buf += chunk
    cid = buf.split(b'"cid":"', 1)[1].split(b'"', 1)[0].decode()
    body = json.dumps({"cid": cid, kind: ident}).encode()
    c = socket.create_connection((HOST, PORT), timeout=10)
    c.sendall(("POST /api/focus HTTP/1.1\r\nHost: %s:%d\r\nOrigin: %s\r\nContent-Type: application/json\r\nContent-Length: %d\r\nConnection: close\r\n\r\n"
               % (HOST, PORT, ORIGIN, len(body))).encode() + body)
    print(kind, ident, "->", c.recv(4096).split(b"\r\n\r\n", 1)[-1].decode(errors="replace"), flush=True); c.close()
    end = time.time() + A.seconds
    s.settimeout(20)
    while time.time() < end:                  # keep reading: a stalled reader is dropped by the hub
        try:
            if not s.recv(65536):
                print(kind, ident, "stream closed"); return
        except socket.timeout:
            pass
    s.close(); print(kind, ident, "done")


ts = [threading.Thread(target=watch, args=("robot", r)) for r in A.robot] + [threading.Thread(target=watch, args=("cell", c)) for c in A.cell]
if len(ts) > 4:
    print("note: the hub runs at most 4 watches at once; the oldest focus is dropped")
for t in ts:
    t.start(); time.sleep(0.3)
for t in ts:
    t.join()
