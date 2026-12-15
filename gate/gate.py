#!/usr/bin/env python3
"""gate.py - the ONLY way a visitor's click reaches the Pi floor (owner Dec 14: "make gateway safe").

Two listeners, both on 127.0.0.1 only:
  :9730 public routes (the Pi hub forwards exactly these three; nothing else exists here):
        GET  /api/gate/status
        POST /api/gate/fix   body {"tote": <int>}   ask the agents to fix the item in that problem-shelf tote
        POST /api/gate/kill  body {}                stop one robot in traffic (the brain picks which, 20 s down)
  :9731 internal routes for the agent watcher on the workstation (reached over ssh; never forwarded by the hub):
        POST /internal/claim                      -> the next queued request (or null); marks it working
        POST /internal/state  {"state":..,"case":..}  what the agents are doing now
        POST /internal/done   {"tote":..,"result":..} the case ended
No free text is accepted anywhere: a fix body is one integer that must be a tote on the problem shelf right now (from the
hub's own live state); a kill body must be empty. Visitor text never reaches an agent: the watcher opens the case from
the arm's own records, exactly like an automatic case. No keys or tokens here.
Limits: one case at a time; queue <= 3; <= 3 accepted fix requests per rolling hour; one fix per visitor per 10 min;
kill <= 1 per minute for everyone. No Start over, no other command, for anyone.
"""
import json, os, socket, threading, time, urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

HUB = os.environ.get("GATE_HUB", "http://127.0.0.1:9700")
BRAIN = (os.environ.get("GATE_BRAIN_HOST", "pi.local"), int(os.environ.get("GATE_BRAIN_PORT", "9311")))
PUB = int(os.environ.get("GATE_PORT", "9730")); INT = int(os.environ.get("GATE_INTERNAL_PORT", "9731"))
STATE_FILE = os.environ.get("GATE_STATE", ((os.environ.get("VERRA_ROOT") or os.path.dirname(os.path.dirname(os.path.abspath(__file__)))) + "/gate/state.json"))
QUEUE_MAX, HOUR_MAX, VISITOR_S, KILL_S, CASE_MAX_S = 3, 3, 600, 60, 3 * 3600

L = threading.Lock()
TOTES = {}; SKUS = {}; LIVE = {"rx_wall": 0.0}
G = {"queue": [], "working": None, "hour": [], "visitor": {}, "kill_at": 0.0, "agent": {"state": "idle"}}

def save():
    try:
        os.makedirs(os.path.dirname(STATE_FILE), exist_ok=True); tmp = STATE_FILE + ".tmp"
        json.dump({k: G[k] for k in ("queue", "working", "hour", "kill_at", "agent")}, open(tmp, "w")); os.replace(tmp, STATE_FILE)
    except OSError: pass

def load():
    try:
        d = json.load(open(STATE_FILE))
        for k in ("queue", "working", "hour", "kill_at", "agent"):
            if k in d: G[k] = d[k]
    except (OSError, ValueError): pass

def follow_hub():
    """the hub's live stream: totes (full in "snap", changed ones in "b") and the sku -> kind table"""
    while True:
        try:
            req = urllib.request.Request(HUB + "/api/stream", headers={"Host": "127.0.0.1", "Accept": "text/event-stream"})
            with urllib.request.urlopen(req, timeout=30) as r:
                ev = None
                for raw in r:
                    line = raw.decode("utf-8", "replace").rstrip("\n")
                    if line.startswith("event:"): ev = line[6:].strip(); continue
                    if not line.startswith("data:") or ev not in ("snap", "b"): continue
                    try: m = json.loads(line[5:])
                    except ValueError: continue
                    with L:
                        if ev == "snap": TOTES.clear()
                        for t in m.get("totes") or []:
                            if isinstance(t, list) and t and isinstance(t[0], int): TOTES[t[0]] = t
                        for s in m.get("skus") or []:
                            if isinstance(s, dict) and "sku" in s: SKUS[s["sku"]] = s.get("kind")
                        LIVE["rx_wall"] = time.time()
        except Exception:
            time.sleep(2)

def shelf():
    with L:
        if time.time() - LIVE["rx_wall"] > 30: return {}          # no live state: nothing may be asked
        return {i: t for i, t in TOTES.items() if len(t) > 4 and t[3] == 4}

def tidy(now):
    G["hour"] = [x for x in G["hour"] if now - x < 3600]
    for v in [v for v, t in G["visitor"].items() if now - t > VISITOR_S]: del G["visitor"][v]
    w = G["working"]
    if w and now - w.get("since", now) > CASE_MAX_S: G["working"] = None; G["agent"] = {"state": "idle"}   # a lost watcher frees the gate

def status():
    now = time.time(); sh = shelf()
    with L:
        tidy(now); w = G["working"]
        fix_open = len(G["hour"]) < HOUR_MAX and len(G["queue"]) < QUEUE_MAX
        reason = None if fix_open else ("hour_limit" if len(G["hour"]) >= HOUR_MAX else "queue_full")
        retry = 0 if fix_open else int(max(1, (3600 - (now - min(G["hour"]))) if G["hour"] and reason == "hour_limit" else 300))
        busy = set([q["tote"] for q in G["queue"]] + ([w["tote"]] if w else []))
        return {"ok": True,
                "agents": {"state": "working" if w else "idle", "tote": w and w["tote"], "kind": w and ((G["agent"] or {}).get("kind") or w.get("kind")), "case": (G["agent"] or {}).get("case") if w else None,
                           "since_s": int(now - w["since"]) if w else None},
                "queue": [{"tote": q["tote"], "position": i + 1} for i, q in enumerate(G["queue"])],
                "shelf": sorted(i for i in sh if i not in busy),
                "fix": {"open": fix_open, "left_this_hour": max(0, HOUR_MAX - len(G["hour"])), "retry_s": retry, "reason": reason},
                "kill": {"open": now - G["kill_at"] >= KILL_S, "retry_s": int(max(0, KILL_S - (now - G["kill_at"])))}}

def fix(tote, who):
    now = time.time(); sh = shelf()
    with L:
        tidy(now)
        if tote not in sh: return 409, {"ok": False, "reason": "not_on_shelf", "retry_s": 0}
        if any(q["tote"] == tote for q in G["queue"]) or (G["working"] and G["working"]["tote"] == tote):
            return 409, {"ok": False, "reason": "already_queued", "retry_s": 0}
        if who in G["visitor"]: return 429, {"ok": False, "reason": "cooldown", "retry_s": int(VISITOR_S - (now - G["visitor"][who]))}
        if len(G["hour"]) >= HOUR_MAX: return 429, {"ok": False, "reason": "hour_limit", "retry_s": int(3600 - (now - min(G["hour"])))}
        if len(G["queue"]) >= QUEUE_MAX: return 409, {"ok": False, "reason": "queue_full", "retry_s": 300}
        t = sh[tote]; G["queue"].append({"tote": tote, "sku": t[4], "kind": SKUS.get(t[4]), "ts": now})
        G["hour"].append(now); G["visitor"][who] = now; save()
        pos = len(G["queue"]) - (0 if G["working"] else 1)
        return 200, {"ok": True, "state": "queued" if pos > 0 else "started", "tote": tote, "position": pos}

def kill(who):
    now = time.time()
    with L:
        if now - G["kill_at"] < KILL_S: return 429, {"ok": False, "reason": "cooldown", "retry_s": int(KILL_S - (now - G["kill_at"]))}
        G["kill_at"] = now; save()
    body = json.dumps({"cmd": "kill", "where": "road", "down_s": 20, "by": "visitor"}).encode()
    socket.socket(socket.AF_INET, socket.SOCK_DGRAM).sendto(body, BRAIN)
    return 200, {"ok": True, "state": "sent"}

def claim():
    with L:
        tidy(time.time())
        if G["working"] or not G["queue"]: return 200, {"ok": True, "next": None, "working": G["working"]}
        q = G["queue"].pop(0); q["since"] = time.time(); G["working"] = q; G["agent"] = {"state": "working"}; save()
        return 200, {"ok": True, "next": q}

class Pub(BaseHTTPRequestHandler):
    server_version = "verra-gate"; sys_version = ""
    def log_message(self, *a): pass
    def reply(self, code, obj):
        b = json.dumps(obj, separators=(",", ":")).encode()
        self.send_response(code); self.send_header("Content-Type", "application/json"); self.send_header("Content-Length", str(len(b)))
        self.send_header("Cache-Control", "no-store"); self.end_headers(); self.wfile.write(b)
    def body(self, cap):
        if self.headers.get("Transfer-Encoding"): return None
        try: n = int(self.headers.get("Content-Length") or "0")
        except ValueError: return None
        if n < 0 or n > cap: return None
        raw = self.rfile.read(n) if n else b"{}"
        try: d = json.loads(raw or b"{}")
        except ValueError: return None
        return d if isinstance(d, dict) else None
    def who(self):
        return (self.headers.get("X-Verra-Visitor") or "local")[:64]
    def do_GET(self):
        self.path = self.path.split("?")[0]
        if self.path == "/api/gate/status": return self.reply(200, status())
        return self.reply(404, {"ok": False, "reason": "not_found"})
    def do_POST(self):
        self.path = self.path.split("?")[0]
        if self.path == "/api/gate/fix":
            d = self.body(32)
            if d is None or set(d) != {"tote"} or type(d["tote"]) is not int or not 0 < d["tote"] < 100000: return self.reply(400, {"ok": False, "reason": "bad_request"})
            return self.reply(*fix(d["tote"], self.who()))
        if self.path == "/api/gate/kill":
            d = self.body(8)
            if d is None or d: return self.reply(400, {"ok": False, "reason": "bad_request"})
            return self.reply(*kill(self.who()))
        return self.reply(404, {"ok": False, "reason": "not_found"})
    def do_PUT(self): self.reply(405, {"ok": False, "reason": "not_found"})
    do_DELETE = do_PATCH = do_PUT

class Int(Pub):
    def do_GET(self):
        if self.path == "/internal/status": return self.reply(200, dict(status(), working=G["working"], queue_full=G["queue"]))
        return self.reply(404, {"ok": False})
    def do_POST(self):
        if self.path == "/internal/claim": return self.reply(*claim())
        d = self.body(4096)
        if d is None: return self.reply(400, {"ok": False})
        with L:
            if self.path == "/internal/state":
                G["agent"] = {k: str(v)[:120] for k, v in d.items()}; save(); return self.reply(200, {"ok": True})
            if self.path == "/internal/done":
                w = G["working"]
                if w and w["tote"] == d.get("tote"): G["working"] = None; G["agent"] = {"state": "idle", "last": str(d.get("result"))[:120]}; save()
                return self.reply(200, {"ok": True})
        return self.reply(404, {"ok": False})

if __name__ == "__main__":
    load(); threading.Thread(target=follow_hub, daemon=True).start()
    for port, h in ((INT, Int),):
        threading.Thread(target=ThreadingHTTPServer(("127.0.0.1", port), h).serve_forever, daemon=True).start()
    print("gate on 127.0.0.1:%d (public routes) and :%d (internal), brain %s:%d" % (PUB, INT, *BRAIN), flush=True)
    ThreadingHTTPServer(("127.0.0.1", PUB), Pub).serve_forever()
