#!/usr/bin/env python3
"""godview.py - the live "God's view" page of the floor: brain, arms, world and agents at work, in plain words.

Serves tools/godview.html at / and a Server-Sent-Events stream at /stream, fed by tailing the hub's live recording
(runs/current/telemetry.jsonl, every datagram the hub receives). Read-only: it sends nothing to the floor.
Heavy, high-rate kinds (joints, watch, vision, ...) are dropped; robot poses are thinned to ~3 Hz per part.

  python3 tools/godview.py [--bind 127.0.0.1] [--port 9608]
"""
import json, os, sys, time, threading, argparse
from http.server import ThreadingHTTPServer, BaseHTTPRequestHandler

HERE = os.path.dirname(os.path.abspath(__file__))
RUNS = os.path.join(os.path.dirname(os.path.dirname(HERE)), "runs")
PAGE = os.path.join(HERE, "godview.html")
DROP = (b'"k":"joints"', b'"k":"watch"', b'"k":"vision"', b'"k":"ipc"', b'"k":"procs"', b'"k":"bin"', b'"k":"loop"',
        b'"k":"attach"', b'"k":"release"', b'"k":"nudge"', b'"k":"zones"', b'"k":"tool"', b'"k":"frame"')
BOOT_BYTES = 6 << 20


SKU_CACHE = {}          # file -> (bytes scanned, [world skus lines])
def skus_lines(fn):
    """the world's catalogue lines (sent once at world start), found anywhere in the recording"""
    pos, lines = SKU_CACHE.get(fn, (0, []))
    try:
        with open(fn, "rb") as f:
            f.seek(pos)
            while True:
                chunk = f.read(8 << 20)
                if not chunk: break
                cut = chunk.rfind(b"\n") + 1
                if cut == 0: break
                for l in chunk[:cut].split(b"\n"):
                    if b'"src":"world","k":"skus"' in l:
                        if lines and b'"t":' in l and len(lines) >= 4: lines = []
                        lines.append(l)
                pos += cut
                f.seek(pos)
    except OSError:
        pass
    SKU_CACHE[fn] = (pos, lines)
    return lines


def current_file():
    p = os.path.join(RUNS, "current")
    return os.path.realpath(p) + "/telemetry.jsonl"


class Thin:
    """keep a line? robots: at most one per part per 0.3 s"""
    def __init__(self): self.last = {}
    def keep(self, b):
        if any(d in b for d in DROP):
            return False
        if b'"k":"robots"' in b:
            i = b.find(b'"r":[[')
            key = b[i + 6:i + 10] if i >= 0 else b""
            now = time.monotonic()
            if now - self.last.get(key, 0) < 0.3:
                return False
            self.last[key] = now
        return True


class H(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def log_message(self, *a): pass

    def do_GET(self):
        if self.path in ("/", "/index.html"):
            body = open(PAGE, "rb").read()
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Cache-Control", "no-store")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers(); self.wfile.write(body); return
        if self.path.startswith("/stream"):
            return self.stream()
        self.send_response(404); self.send_header("Content-Length", "0"); self.end_headers()

    def send_batch(self, ev, lines):
        if not lines:
            return
        data = b"[" + b",".join(lines) + b"]"
        self.wfile.write(b"event: " + ev.encode() + b"\ndata: " + data + b"\n\n")
        self.wfile.flush()

    def stream(self):
        self.send_response(200)
        for k, v in (("Content-Type", "text/event-stream"), ("Cache-Control", "no-store"), ("X-Accel-Buffering", "no"), ("Connection", "keep-alive"), ("Access-Control-Allow-Origin", "*")):
            self.send_header(k, v)
        self.end_headers()
        try:
            while True:                       # one loop per recording (the hub starts a new one on a scenario change)
                fn = current_file()
                thin = Thin()
                try:
                    f = open(fn, "rb")
                except OSError:
                    time.sleep(2); continue
                size = os.path.getsize(fn)
                f.seek(max(0, size - BOOT_BYTES))
                if size > BOOT_BYTES:
                    f.readline()
                boot = [l.rstrip(b"\n") for l in f.read().split(b"\n") if l.strip() and not any(d in l for d in DROP)]
                # thin the boot: keep only the newest robots lines (last 3 per part are plenty)
                seen = {}; keep = []
                for l in reversed(boot):
                    if b'"k":"robots"' in l:
                        i = l.find(b'"r":[['); key = l[i + 6:i + 10]
                        seen[key] = seen.get(key, 0) + 1
                        if seen[key] > 1:
                            continue
                    keep.append(l)
                keep.reverse()
                self.wfile.write(b"event: run\ndata: " + json.dumps({"file": fn.split("/")[-2]}).encode() + b"\n\n")
                self.send_batch("boot", skus_lines(fn))
                for i in range(0, len(keep), 3000):
                    self.send_batch("boot", keep[i:i + 3000])
                self.wfile.write(b"event: live\ndata: {}\n\n"); self.wfile.flush()
                buf = b""; last_ping = time.monotonic()
                while True:
                    chunk = f.read()
                    if chunk:
                        buf += chunk
                        *lines, buf = buf.split(b"\n")
                        out = [l for l in lines if l.strip() and thin.keep(l)]
                        self.send_batch("ev", out)
                    else:
                        if current_file() != fn:
                            break
                        if time.monotonic() - last_ping > 15:
                            self.wfile.write(b": ping\n\n"); self.wfile.flush(); last_ping = time.monotonic()
                        time.sleep(0.25)
                f.close()
        except (BrokenPipeError, ConnectionResetError):
            return


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--bind", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=9608)
    a = ap.parse_args()
    srv = ThreadingHTTPServer((a.bind, a.port), H)
    srv.daemon_threads = True
    print("godview on http://%s:%d/ (tailing %s)" % (a.bind, a.port, current_file()), flush=True)
    srv.serve_forever()


if __name__ == "__main__":
    main()
