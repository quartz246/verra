#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""capture_server.py - read-only server for the page's capture mode (film frames), separate from the live hub.

    python3 -I hub/capture_server.py [--bind 127.0.0.1] [--port 9605]

Serves the same site/ files as the hub (same CSP) and, read-only:
  GET api/runlog?run=<id>          the run's raw telemetry.jsonl (gzip when accepted)
  GET api/runs                     recorded runs
  GET api/frame?run=<id>&f=frames/<name>.f32
  GET api/skill?name=<kind>_v<N>.c
  GET api/src?f=brain/src/<file>.c|cell/src/<file>.c|common/<file>.h
No telemetry, no commands, no writes. Python 3 standard library only.
"""
import argparse, gzip, hashlib, http.server, json, os, re, socketserver

HERE = os.path.dirname(os.path.realpath(__file__)); VERRA = os.path.dirname(HERE)
ap = argparse.ArgumentParser()
ap.add_argument("--bind", default="127.0.0.1"); ap.add_argument("--port", type=int, default=9605)
ap.add_argument("--runs", default=os.path.join(VERRA, "runs")); ap.add_argument("--site", default=os.path.join(VERRA, "site"))
ap.add_argument("--skills", default=os.path.join(VERRA, "skills"))
ap.add_argument("--selfimprove", default=os.path.join(VERRA, "agent", "selfimprove", "curve.json"), help="engineer-agent curve (qnx3)")
ap.add_argument("--learning", default=os.path.join(VERRA, "agent", "learning", "learning.json"), help="learning-loop generations (Fable)")
A = ap.parse_args()
SLICES = os.path.join(HERE, "slices")
import collections, threading
RUNLOG_CACHE = collections.OrderedDict()      # (path, size, watch) -> {"raw", "gz"}: the last 3 run logs, so parallel captures of two runs don't rebuild each other
RUNLOG_LOCK = threading.Lock()
def run_dir(name):                      # a run folder, or a slice of a long run made by tools/split_run.py (hub/slices)
    d = os.path.join(A.runs, name)
    return d if os.path.isdir(d) or not os.path.isdir(os.path.join(SLICES, name)) else os.path.join(SLICES, name)


RUN_RE = re.compile(r"^[0-9]{8}-[0-9]{6}(-[A-Za-z0-9_]{1,32})?$")
FRAME_RE = re.compile(r"^frames/[A-Za-z0-9_.-]{1,96}\.f32$")
SKILL_RE = re.compile(r"^[a-z0-9_]{1,40}_v[0-9]{1,4}\.c$")
SRC_RE = re.compile(r"^(brain/src|cell/src|common)/[A-Za-z0-9_]{1,40}\.[ch]$")
SITE_RE = re.compile(r"^(index\.html|app\.js|view3d\.js|style\.css|favicon\.svg|vendor/three-0\.170\.0/[A-Za-z]+(\.module\.min)?\.js|models(_v2)?/[a-z_]+\.glb|vendor/plex/ibm-plex-(sans|mono)-latin-[456]00-normal\.woff2)$")
TYPES = {".html": "text/html; charset=utf-8", ".js": "text/javascript; charset=utf-8", ".css": "text/css; charset=utf-8", ".svg": "image/svg+xml",
         ".glb": "model/gltf-binary", ".woff2": "font/woff2"}
CSP = ("default-src 'none'; script-src 'self'; style-src 'self'; img-src 'self' data: blob:; font-src 'self'; connect-src 'self'; "
       "base-uri 'none'; form-action 'none'; frame-ancestors 'none'")


class H(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"; server_version = "verra-capture"; sys_version = ""

    def log_message(self, *a):
        pass

    def raw(self, code, body, ctype, extra):          # already encoded: no second gzip
        self.send_response(code)
        for k, v in (("Content-Type", ctype), ("Content-Length", str(len(body))), ("Cache-Control", "no-cache"),
                     ("X-Content-Type-Options", "nosniff"), ("Content-Security-Policy", CSP), ("Referrer-Policy", "no-referrer")):
            self.send_header(k, v)
        for k, v in extra.items():
            self.send_header(k, v)
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def send(self, code, body, ctype="application/json; charset=utf-8", extra=None):
        if isinstance(body, str):
            body = body.encode()
        if len(body) > 2048 and "gzip" in (self.headers.get("Accept-Encoding") or "") and not ctype.startswith(("font/", "model/")):
            body = gzip.compress(body, 5); extra = dict(extra or {}, **{"Content-Encoding": "gzip", "Vary": "Accept-Encoding"})
        self.send_response(code)
        for k, v in (("Content-Type", ctype), ("Content-Length", str(len(body))), ("Cache-Control", "no-cache"),
                     ("X-Content-Type-Options", "nosniff"), ("Content-Security-Policy", CSP), ("Referrer-Policy", "no-referrer")):
            self.send_header(k, v)
        for k, v in (extra or {}).items():
            self.send_header(k, v)
        self.end_headers(); self.wfile.write(body)

    def file(self, base, rel, ctype, cap=64 << 20, extra=None):
        base = os.path.realpath(base); p = os.path.realpath(os.path.join(base, rel))
        if not p.startswith(base + os.sep) or not os.path.isfile(p) or os.path.getsize(p) > cap:
            return self.send(404, '{"ok":false,"err":"not found"}')
        with open(p, "rb") as fh:
            data = fh.read()
        return self.send(200, data, ctype, extra)

    def do_GET(self):
        from urllib.parse import urlsplit, parse_qs
        u = urlsplit(self.path); path = u.path; qs = parse_qs(u.query, max_num_fields=8); q = lambda k: (qs.get(k) or [""])[0]
        if path in ("/", "/index.html"):
            return self.file(A.site, "index.html", TYPES[".html"])
        if SITE_RE.match(path[1:]):
            return self.file(A.site, path[1:], TYPES[os.path.splitext(path)[1]])
        if path == "/api/runlog":
            if not RUN_RE.match(q("run")):
                return self.send(400, '{"ok":false,"err":"bad run"}')
            # long runs (the hero run passes 200 MB): the per-unit "watch" lines (half the bytes) are left out unless watch=1;
            # nothing else is dropped. Cached per (run, size, watch) so a capture loop reloading the page costs one pass.
            p = os.path.realpath(os.path.join(run_dir(q("run")), "telemetry.jsonl"))
            if not (p.startswith(os.path.realpath(A.runs) + os.sep) or p.startswith(os.path.realpath(SLICES) + os.sep)) or not os.path.isfile(p):
                return self.send(404, '{"ok":false,"err":"not found"}')
            keep_watch = q("watch") == "1"; size = os.path.getsize(p); key = (p, size, keep_watch)
            with RUNLOG_LOCK:
                ent = RUNLOG_CACHE.get(key)
                if ent is None:
                    if size > (1 << 30):
                        return self.send(413, '{"ok":false,"err":"run log over 1 GB"}')
                    out = []
                    with open(p, "rb") as fh:
                        for line in fh:
                            if not keep_watch and b'"k":"watch"' in line:
                                continue
                            out.append(line)
                    ent = RUNLOG_CACHE[key] = {"raw": b"".join(out), "gz": None}; out = None
                    while len(RUNLOG_CACHE) > 3:
                        RUNLOG_CACHE.popitem(last=False)
                RUNLOG_CACHE.move_to_end(key)
                if "gzip" in (self.headers.get("Accept-Encoding") or "") and ent["gz"] is None:
                    ent["gz"] = gzip.compress(ent["raw"], 3)
            if "gzip" in (self.headers.get("Accept-Encoding") or ""):
                return self.raw(200, ent["gz"], "application/x-ndjson", {"Content-Encoding": "gzip", "Vary": "Accept-Encoding"})
            return self.raw(200, ent["raw"], "application/x-ndjson", {})
        if path == "/api/runmeta":                   # the run's meta.json (platform, targets) for chips in the film
            if not RUN_RE.match(q("run")):
                return self.send(400, '{"ok":false,"err":"bad run"}')
            return self.file(run_dir(q("run")), "meta.json", "application/json; charset=utf-8", cap=1 << 20)
        if path == "/api/learning":                  # the learning loop's generations (Fable's learn.py -> agent/learning/learning.json)
            try:
                with open(A.learning, "rb") as fh:
                    body = fh.read(4 << 20)
                json.loads(body)
            except (OSError, ValueError):
                return self.send(404, '{"ok":false,"err":"no learning results yet"}')
            return self.send(200, body)
        if path == "/api/selfimprove":               # the engineer agent's improvement curve, as qnx3 wrote it
            try:
                with open(A.selfimprove, "rb") as fh:
                    body = fh.read(4 << 20)
                json.loads(body)
            except (OSError, ValueError):
                return self.send(404, '{"ok":false,"err":"no self-improvement results yet"}')
            return self.send(200, body)
        if path == "/api/loadproof":                 # the same under-load proof the hub serves (hub/loadproof.py)
            import sys
            if HERE not in sys.path: sys.path.insert(0, HERE)
            import loadproof
            run = q("run")
            if not run:
                c = [n for n in sorted(os.listdir(A.runs), reverse=True) if re.search(r"-stress\d+_qnx$", n)]
                run = c[0] if c else ""
            d = loadproof.build(os.path.join(A.runs, run)) if RUN_RE.match(run) else None
            return self.send(200, json.dumps(d)) if d else self.send(404, '{"ok":false}')
        if path == "/api/stress":                    # the same results the hub serves (hub/stress.py)
            import sys
            if HERE not in sys.path: sys.path.insert(0, HERE)
            import stress
            d = stress.build(os.path.join(VERRA, "brain", "bench", "ramp"))
            return self.send(200, json.dumps(d)) if d else self.send(404, '{"ok":false,"err":"no stress results yet"}')
        if path == "/api/runs":
            out = []
            for n in sorted(os.listdir(A.runs), reverse=True)[:200]:
                p = os.path.join(A.runs, n, "telemetry.jsonl")
                if RUN_RE.match(n) and os.path.isfile(p):
                    out.append({"run": n, "bytes": os.path.getsize(p)})
            return self.send(200, json.dumps({"runs": out}))
        if path == "/api/frame":
            if not RUN_RE.match(q("run")) or not FRAME_RE.match(q("f")):
                return self.send(400, '{"ok":false}')
            f = q("f"); sub = f.split("/", 1) if "/" in f else ["", f]     # frames/<file>: resolve inside that folder (a slice links the run's frames)
            return self.file(os.path.join(run_dir(q("run")), sub[0]), sub[1], "application/octet-stream", 4 << 20)
        if path == "/api/skill":
            if not SKILL_RE.match(q("name")):
                return self.send(400, '{"ok":false}')
            p = os.path.join(A.skills, q("name"))
            sha = hashlib.sha256(open(p, "rb").read()).hexdigest() if os.path.isfile(p) else ""
            return self.file(A.skills, q("name"), "text/plain; charset=utf-8", 65536, {"X-Skill-Sha256": sha})
        if path == "/api/src":
            f = q("f")
            if not SRC_RE.match(f) or f == "cell/src/grasp_net_weights.h":
                return self.send(400, '{"ok":false}')
            return self.file(VERRA, f, "text/plain; charset=utf-8", 262144)
        return self.send(404, '{"ok":false,"err":"not found"}')


class S(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True; allow_reuse_address = True
    request_queue_size = 128          # Chrome opens many connections at once; a busy thread must not make the backlog (5) overflow into resets


if __name__ == "__main__":
    print("capture server on %s:%d" % (A.bind, A.port), flush=True)
    S((A.bind, A.port), H).serve_forever()
