#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""hub.py - Verra telemetry hub and live-page server (contract v1.1). Python 3 standard library only.

    python3 -I hub/hub.py [--bind 127.0.0.1] [--http-port 9600] [--udp-port 9610] [--cmd 127.0.0.1:9611]

What it does
  * UDP telemetry in (one JSON object per datagram), stamps "rx" (hub CLOCK_MONOTONIC ns), appends every line to
    runs/<run_id>/telemetry.jsonl, keeps the latest floor state.
  * Browsers: GET  api/stream            Server-Sent Events, live (snapshot, then 10 Hz coalesced batches)
              GET  api/replay?run=&t=&speed=   the same feed played from a recorded run (scrub = reconnect with t)
              GET  api/runs              recorded runs
              GET  api/frame?run=&f=frames/<name>.f32   a camera frame of a help request (run folder only)
              POST api/cmd               a command; validated, rate limited, forwarded to the brain, logged "op cmd"
              GET  /, /app.js, /style.css ...  the page (site/), strict CSP, scripts from 'self' only
  * The hub owns the run id: runs/<run_id>/ (+ meta.json) and the symlink runs/current.
Limits: max connections (total and per IP), max SSE clients (total and per IP), bounded per-client queues (a slow
client is dropped, never buffered), per-IP + global token buckets per command, Host/Origin allowlists, 2 KB bodies,
file access only inside the site folder and inside one run folder, by checked names.
"""
import argparse, collections, hashlib, http.server, json, math, os, re, secrets, socket, socketserver, sys, zlib
import threading, time, queue, pickle
from urllib.parse import urlsplit, parse_qs
import urllib.request, urllib.error   # gate_fwd (qnx2)

VERSION = "hub-0.1"
HERE = os.path.dirname(os.path.realpath(__file__))
VERRA = os.path.dirname(HERE)

ap = argparse.ArgumentParser()
ap.add_argument("--bind", default="127.0.0.1", help="HTTP bind address (private only until the owner says yes)")
ap.add_argument("--http-port", type=int, default=9600)
ap.add_argument("--udp-bind", default="127.0.0.1", help="telemetry bind address(es), comma separated")
ap.add_argument("--udp-port", type=int, default=9610)
ap.add_argument("--cmd", default="127.0.0.1:9611", help="brain command port (UDP)")
ap.add_argument("--world-ctl", default="127.0.0.1:9621", help="worldsim control port (UDP), gets scenario commands (v1.3)")
ap.add_argument("--scenario-cooldown-s", type=float, default=120.0)
ap.add_argument("--runs", default=os.path.join(VERRA, "runs"))
ap.add_argument("--site", default=os.path.join(VERRA, "site"))
ap.add_argument("--skills", default=os.path.join(VERRA, "skills"), help="deployed skill sources, served read-only (v1.6)")
ap.add_argument("--run-id", default="")
ap.add_argument("--label", default="", help="suffix of the run id, [A-Za-z0-9_]")
ap.add_argument("--no-log", action="store_true", help="do not create a run folder (page development only)")
ap.add_argument("--hosts", default="127.0.0.1,localhost,127.0.0.1,verra.example.com",
                help="Host header names accepted (port ignored)")
ap.add_argument("--origins", default="https://verra.example.com",
                help="extra Origins accepted on POST besides http(s)://<accepted host>[:port]")
ap.add_argument("--trusted-proxies", default="", help="peer IPs whose X-Forwarded-For / CF-Connecting-IP is believed")
ap.add_argument("--max-conns", type=int, default=400)
ap.add_argument("--max-conns-ip", type=int, default=24)
ap.add_argument("--max-sse", type=int, default=200)
ap.add_argument("--max-sse-ip", type=int, default=8)
ap.add_argument("--max-replays", type=int, default=24)
ap.add_argument("--person-auto-off-s", type=float, default=45.0)
ap.add_argument("--max-out-mbit", type=float, default=20.0, help="outbound budget for all streams; new live viewers past it get a replay")
ap.add_argument("--robot-hz", type=float, default=5.0, help="robot poses per second in the browser feed (page interpolates)")
ap.add_argument("--gate", default="", help="host:port of gate.py: pass /api/gate/{status,fix,kill} to it (qnx2 Dec 14; off when empty)")
ap.add_argument("--visitor-cmds", default="", help="comma list of commands visitors may send (qnx2 Dec 14); empty = all")
A = ap.parse_args()

HOSTS = set(h.strip().lower() for h in A.hosts.split(",") if h.strip())
EXTRA_ORIGINS = set(o.strip().lower() for o in A.origins.split(",") if o.strip())
TRUSTED = set(p.strip() for p in A.trusted_proxies.split(",") if p.strip())
CMD_ADDR = (A.cmd.rsplit(":", 1)[0], int(A.cmd.rsplit(":", 1)[1]))
WORLD_ADDR = (A.world_ctl.rsplit(":", 1)[0], int(A.world_ctl.rsplit(":", 1)[1]))
SCENARIOS = ("ecommerce", "car_factory", "dense")
SPECS = {"robot_speed": (0.5, 3.0), "robot_accel": (0.3, 2.0), "arm_speed": (0.5, 2.5), "stop_radius": (1.0, 3.0),
         "orders_per_min": (0, 600), "help_timeout": (5, 60), "cells": (1, 8)}
RUN_RE = re.compile(r"^[0-9]{8}-[0-9]{6}(-[A-Za-z0-9_]{1,32})?$")
FRAME_RE = re.compile(r"^frames/[A-Za-z0-9_.-]{1,96}\.f32$")
SITE_FILES = {"index.html": "text/html; charset=utf-8", "app.js": "text/javascript; charset=utf-8",
              "view3d.js": "text/javascript; charset=utf-8",
              "style.css": "text/css; charset=utf-8", "favicon.svg": "image/svg+xml"}
SITE_EXTRA = re.compile(r"^(vendor/three-0\.170\.0/[A-Za-z]+(\.module\.min)?\.js|models(_v2)?/[a-z_]+\.glb|vendor/plex/ibm-plex-(sans|mono)-latin-[456]00-normal\.woff2)$")
EXT_TYPES = {".js": "text/javascript; charset=utf-8", ".glb": "model/gltf-binary", ".woff2": "font/woff2"}
GZ_CACHE = {}                                  # path -> (mtime, gzip bytes)
CSP = ("default-src 'none'; script-src 'self'; style-src 'self'; img-src 'self' data: blob:; font-src 'self'; connect-src 'self'; "
       "base-uri 'none'; form-action 'none'; frame-ancestors 'none'")
SALT = secrets.token_bytes(16)                    # per hub start: visitor hashes are not linkable across runs
MAX_FRAME_BYTES = 4 << 20
EVENT_KINDS = {"order", "pick", "robot_down", "robot_up", "help", "attach", "release", "cmd", "vision", "loop",
               "help_answer", "miss", "adapt", "start", "gate", "deploy", "rollback", "load", "nudge", "error", "tool", "reset", "visit", "collision", "case", "say", "preloaded", "retry", "kill_choice", "detour", "stress", "restock"}
NOTABLE_BRAIN_TRACE = {"down", "restart", "exception", "load", "unload", "stop", "person", "collision"}
SKILL_RE = re.compile(r"^[a-z0-9_]{1,40}_v[0-9]{1,4}\.c$")


def log(*a):
    sys.stderr.write(time.strftime("%Y-%m-%d %H:%M:%S ") + " ".join(str(x) for x in a) + "\n"); sys.stderr.flush()


def num(v):
    return isinstance(v, (int, float)) and not isinstance(v, bool) and math.isfinite(v)


def isint(v):
    return isinstance(v, int) and not isinstance(v, bool)


# ====================================================================== floor state (live and replay share it)

# ====================================================================== ANALYZE: run statistics built from the log
class Stats:
    """Aggregates for the ANALYZE view, updated line by line (live and replay build the same numbers from the same log).
    Every figure says how it is measured in the page; here only counting happens."""
    UTIL = ("carrying", "driving_empty", "waiting", "loading", "idle", "charging", "down", "stopped_for_person")
    HB = [0, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000, 1e12]          # loop lateness bucket edges, us

    def __init__(self):
        self.t0 = None; self.minute = {}                       # minute index -> items done
        self.orders = {}; self.cycle = []                      # order -> rx new; finished cycle times (s)
        self.util = {}; self.last_r = {}                       # robot -> [seconds per UTIL]; robot -> (rx, state, tote, x, y)
        self.heat = {}; self.heat_wait = {}; self.grid = 0.5; self.w = self.h = 0
        self.prod = {}                                         # sku -> [picks, first_try_ok, tries, ok]
        self.ladder = [0, 0, 0, 0, 0]                          # finished at layer 1..4, exception
        self.vision_ms = []; self.pick_ms = []; self.late_hist = [0] * (len(self.HB) - 1); self.late_n = 0
        self.min_sep = []; self.stops = 0; self.react_ms = []; self.restarts = []; self.kill_rx = {}
        self.stock = {}                                        # stock tote -> (sku, items)
        self.target = None
        self.ipc = None; self.procs = None; self.skills = {}; self.deaths = 0; self.detect_ms = []; self.down_rx = {}

    def _cap(self, lst, n=4000):
        if len(lst) > n:
            del lst[:len(lst) - n]

    def apply(self, m, k, src, rx):
        if not isint(rx):
            return
        if self.t0 is None:
            self.t0 = rx
        if k == "map" and isint(m.get("w")):
            self.w, self.h = m["w"], m["h"]
            if isinstance(m.get("fixed"), dict) and num(m["fixed"].get("grid_m")):
                self.grid = float(m["fixed"]["grid_m"])
            if m.get("target"):
                self.target = m["target"]
        elif k == "order":
            ev = m.get("ev")
            if ev == "new" and isint(m.get("order")) and m["order"] not in self.orders:
                self.orders[m["order"]] = rx
            elif ev == "line_done":
                mi = (rx - self.t0) // 60_000_000_000; self.minute[mi] = self.minute.get(mi, 0) + 1
            elif ev in ("shipped", "done") and m.get("order") in self.orders:
                t_new = self.orders.pop(m["order"]); self.cycle.append(round((rx - t_new) / 1e9, 2)); self._cap(self.cycle)
            if ev in ("line_exception",) or (ev == "line_manual" and not getattr(self, "_saw_exc", False)):
                self.ladder[4] += 1
            if ev == "line_exception":
                self._saw_exc = True
        elif k == "robots" and isinstance(m.get("r"), list):
            g = self.grid or 0.5
            for r in m["r"]:
                if not (isinstance(r, list) and len(r) >= 6 and isint(r[0])):
                    continue
                prev = self.last_r.get(r[0])
                if prev:
                    dt = (rx - prev[0]) / 1e9
                    if 0 < dt < 2:
                        st, tote = prev[1], prev[2]
                        cat = {1: "carrying" if tote else "driving_empty", 2: "loading", 3: "waiting", 0: "idle", 4: "charging", 5: "down", 6: "stopped_for_person"}.get(st, "idle")
                        u = self.util.setdefault(r[0], [0.0] * len(self.UTIL)); u[self.UTIL.index(cat)] += dt
                        cell = (int(prev[3] / g), int(prev[4] / g))
                        self.heat[cell] = self.heat.get(cell, 0) + dt
                        if st in (3, 6):
                            self.heat_wait[cell] = self.heat_wait.get(cell, 0) + dt
                self.last_r[r[0]] = (rx, int(r[4]), int(r[5]), float(r[1]), float(r[2]))
        elif k == "pick" and src == "cell":
            tote = m.get("tote"); sku = m.get("sku")
            if not isint(sku) and isint(tote) and tote >= 1000 and tote < 5000:
                sku = (tote - 1000) % 24                       # v1.4 rule
            if isint(sku):
                p = self.prod.setdefault(sku, [0, 0, 0, 0]); p[0] += 1
                tries = m.get("tries") if isint(m.get("tries")) else m.get("layer", 1)
                p[2] += tries if isint(tries) else 1
                if m.get("ok"): p[3] += 1
                if m.get("ok") and (m.get("layer") == 1) and (tries in (1, None)): p[1] += 1
            if m.get("ok") and isint(m.get("layer")) and 1 <= m["layer"] <= 4:
                self.ladder[m["layer"] - 1] += 1
            if num(m.get("ms")):
                self.pick_ms.append(round(m["ms"] / 1000, 2)); self._cap(self.pick_ms)
        elif k == "vision" and num(m.get("ms")):
            self.vision_ms.append(round(m["ms"], 1)); self._cap(self.vision_ms)
        elif k == "loop":
            for key in ("late_us_max", "late_max_us"):
                v = m.get(key)
                if num(v):
                    i = next(j for j in range(len(self.HB) - 1) if v < self.HB[j + 1]); self.late_hist[i] += 1; self.late_n += 1
                    break
        elif k == "metric":
            if num(m.get("min_sep_m")) and m["min_sep_m"] >= 0:
                self.min_sep.append([round((rx - self.t0) / 1e9, 1), m["min_sep_m"]]); self._cap(self.min_sep, 3600)
        elif k == "procs":
            pr = self.procs or {"robots": None, "totals": None, "brain": None, "cells": [], "skills": [], "ipc": None}
            if m.get("part") == "robots" and isinstance(m.get("robots"), list):
                pr["robots"] = {"cols": m.get("cols"), "rows": m["robots"][:256], "rx": rx}
            else:
                for kk in ("totals", "brain", "cells", "skills", "ipc"):
                    if kk in m: pr[kk] = m[kk]
                pr["rx"] = rx
            self.procs = pr
        elif k == "skill" and src == "cell":
            nm = str(m.get("skill") or m.get("name") or "?")[:40]; sk = self.skills.setdefault(nm, {"strikes": 0, "rollbacks": 0, "answers": 0, "late": 0})
            ev = str(m.get("ev") or m.get("result") or "")
            if "strike" in ev or m.get("strike"): sk["strikes"] += 1
            if "rollback" in ev: sk["rollbacks"] += 1
            if ev in ("answered", "ok", "plan"): sk["answers"] += 1
            if "late" in ev: sk["late"] += 1
        elif k == "rollback" and src == "agent":
            sk = self.skills.setdefault(str(m.get("skill", "?"))[:40], {"strikes": 0, "rollbacks": 0, "answers": 0, "late": 0}); sk["rollbacks"] += 1
        elif k == "robot_down":
            self.deaths += 1; self.down_rx[m.get("robot")] = rx
        elif k == "ipc":
            self.ipc = {kk: vv for kk, vv in m.items() if kk not in ("t", "src", "k")}
            if num(m.get("stop_react_ms_max")) and m.get("stop_events"):
                self.stops = m["stop_events"]
                if m["stop_react_ms_max"] > 0:
                    self.react_ms.append(m["stop_react_ms_max"]); self._cap(self.react_ms, 500)
        elif k == "cmd" and isinstance(m.get("sent"), dict) and m["sent"].get("cmd") == "kill":
            self.kill_rx[m["sent"].get("robot")] = rx
        if k == "robot_down" and m.get("robot") in self.kill_rx:
            self.restarts.append(round((rx - self.kill_rx.pop(m["robot"])) / 1e6, 1)); self._cap(self.restarts, 500)
        if k == "robot_down" and num(m.get("detect_ms")):
            self.detect_ms.append(m["detect_ms"]); self._cap(self.detect_ms, 500)
        elif k == "bin" and isint(m.get("tote")) and 1000 <= m["tote"] < 5000:
            items = m.get("items") if isinstance(m.get("items"), list) else []
            self.stock[m["tote"]] = ((m["tote"] - 1000) % 24 if not isint(m.get("sku")) else m["sku"], len(items))

    def out(self, heat=True):
        mins = sorted(self.minute.items())
        o = {"target": self.target, "span_s": None,
             "throughput": [[k, v * 60] for k, v in mins[-720:]],
             "cycle_s": self.cycle[-2000:], "open_orders": len(self.orders),
             "util_cats": self.UTIL, "util": {str(k): [round(x, 1) for x in v] for k, v in self.util.items()},
             "prod": {str(k): v for k, v in self.prod.items()}, "ladder": self.ladder,
             "vision_ms": self.vision_ms[-2000:], "pick_s": self.pick_ms[-2000:],
             "late_edges": self.HB[:-1], "late_hist": self.late_hist, "late_n": self.late_n,
             "min_sep": self.min_sep[-1800:], "stops": self.stops, "react_ms": self.react_ms[-300:], "restart_ms": self.restarts[-300:],
             "ipc": self.ipc, "procs": self.procs, "skills": self.skills, "deaths": self.deaths, "detect_ms": self.detect_ms[-300:]}
        st = {}
        for sku, n in self.stock.values():
            st[str(sku)] = st.get(str(sku), 0) + n
        o["stock"] = st
        if heat:
            o["grid"] = self.grid; o["w"] = self.w; o["h"] = self.h
            o["heat"] = [[x, y, round(v, 1)] for (x, y), v in self.heat.items()]
            o["heat_wait"] = [[x, y, round(v, 1)] for (x, y), v in self.heat_wait.items()]
        return o

class Floor:
    """Latest state of the floor, built from telemetry lines. take_batch() gives what changed since the last call."""

    def __init__(self):
        self.map_parts = {}; self.map = None; self.map_ver = 0
        self.robots = {}; self.totes = {}; self.bins = collections.OrderedDict(); self.skus = None; self.held_items = {}; self.cases = collections.OrderedDict()
        self.joints = {}; self.vision = {}; self.loop = {}; self.metric = None
        self.person = None; self.person_rx = 0
        self.helps = {}; self.rx = 0; self.lines = 0; self.t0 = 0; self.tote_size = None; self.zfloor = None; self.scn_reply = None
        self._d_robots = set(); self._d_rstate = set(); self._d_totes = set(); self._d_bins = set(); self._d_joints = set()
        self._d_map = self._d_metric = self._d_helps = self._d_skus = False
        self._events = []
        # v1.6 engineer agent: everything the Engineer panel needs, rebuilt from telemetry (live and replay alike)
        self.agent = {"adapts": [], "jobs": {}, "versions": {}, "rollbacks": [], "kstats": {}, "kind_sku": {}, "kpick": {}}
        # v1.8 focus view: latest planned route per robot, recent decisions per robot/cell, latest watch per entity
        self.stats = Stats()
        self.routes = {}; self.traces = {}; self.watch = {}; self._d_routes = set(); self._new_traces = []; self._new_watch = {}
        self._d_agent = False

    def _agent(self, m):
        a, k = self.agent, m.get("k")
        keep = {kk: vv for kk, vv in m.items() if kk not in ("src", "t")}
        if k == "adapt" and m.get("src") == "brain":
            a["adapts"] = (a["adapts"] + [keep])[-10:]
            if isinstance(m.get("kind"), str) and isint(m.get("sku")):
                a["kind_sku"][m["kind"]] = m["sku"]
        elif m.get("src") == "agent" and k in ("start", "gate", "deploy"):
            job = str(m.get("job", "?"))[:32]
            j = a["jobs"].setdefault(job, {"job": job, "start": None, "gates": [], "deploy": None})
            if k == "start": j["start"] = keep
            elif k == "gate": j["gates"] = (j["gates"] + [keep])[-12:]
            else:
                # the harness sends skill=<kind>, name=<kind>_v<N> (v1.6 text had skill=<kind>_v<N>); accept both
                name = str(m.get("name") or m.get("skill", ""))
                if "_v" not in name and isint(m.get("version")):
                    name = "%s_v%d" % (name, m["version"])
                keep["skill"] = name
                j["deploy"] = keep
                kind = str(m.get("kind") or name.rsplit("_v", 1)[0])
                a["versions"][kind] = {"skill": name, "version": m.get("version"), "sha256": m.get("sha256"), "rx": m.get("rx")}
            if len(a["jobs"]) > 12:
                del a["jobs"][next(iter(a["jobs"]))]
        elif m.get("src") == "agent" and k == "rollback":
            a["rollbacks"] = (a["rollbacks"] + [keep])[-10:]
            kind = str(m.get("skill", ""))
            kind = kind.rsplit("_v", 1)[0] if "_v" in kind else kind
            a["versions"][kind] = {"skill": "%s_v%s" % (kind, m.get("version")) if m.get("version") not in (None, 0) else "builtin",
                                   "version": m.get("version"), "rx": m.get("rx"), "after_rollback": True}
        elif k == "skill" and m.get("src") == "brain" and isinstance(m.get("kind"), str):
            # the program the brain asks the cells to use for a product (CONTRACT v1.6): "" / builtin = built-in
            nm = m.get("name") or "builtin"
            a["versions"][m["kind"]] = {"skill": nm, "version": m.get("version"), "rx": m.get("rx"), "from": "brain", "rollback": bool(m.get("rollback"))}
            if isinstance(m.get("skus"), list):
                a["kind_sku"][m["kind"]] = m["skus"]
        elif k == "pick" and m.get("src") == "cell" and isint(m.get("sku")):
            # per product and per program that actually picked (cell pick.skill): finished, problem shelf, tries
            kind = next((x.get("kind") for x in (self.skus or []) if isinstance(x, dict) and x.get("sku") == m["sku"]), None) or ("SKU %d" % m["sku"])
            st = a["kpick"].setdefault(kind, {}).setdefault(str(m.get("skill") or "builtin")[:48], [0, 0, 0, 0])
            st[0] += 1 if m.get("ok") else 0
            st[1] += 1 if m.get("exception") else 0
            st[2] += m["tries"] if isint(m.get("tries")) else 0
            st[3] += 1
        elif k == "order" and m.get("ev") in ("line_done", "line_exception", "line_manual") and isint(m.get("sku")):
            if m["ev"] == "line_manual" and a.get("_saw_exc"):
                return False
            if m["ev"] == "line_exception":
                a["_saw_exc"] = True
            # counted per SKU from the start of the run, so "before" exists by the time a kind is flagged
            kind = next((kk for kk, ss in a["kind_sku"].items() if ss == m["sku"]), None)
            ver = a["versions"].get(kind, {}).get("skill", "builtin") if kind else "builtin"
            st = a["kstats"].setdefault(str(m["sku"]), {}).setdefault(ver, [0, 0])
            st[0 if m["ev"] == "line_done" else 1] += 1
        else:
            return False
        return True

    # --- input
    def apply(self, m):
        k, src = m.get("k"), m.get("src")
        rx = m.get("rx", 0)
        if isint(rx) and rx > self.rx:
            self.rx = rx
            if not self.t0:
                self.t0 = rx
        self.lines += 1
        if k == "robots" and isinstance(m.get("r"), list):
            for r in m["r"]:
                if isinstance(r, list) and len(r) >= 6 and isint(r[0]) and 0 <= r[0] < 4096 and all(num(v) for v in r[1:6]):
                    new = [r[0], round(r[1], 2), round(r[2], 2), round(r[3], 2), int(r[4]), int(r[5])]
                    old = self.robots.get(r[0])
                    if old != new:
                        self.robots[r[0]] = new; self._d_robots.add(r[0])
                        if old is None or old[4:] != new[4:]:
                            self._d_rstate.add(r[0])
        elif k == "totes" and isinstance(m.get("totes", m.get("t")), list):   # list under "totes" (proposed) or "t" (v1.1 text)
            for t in m.get("totes", m.get("t")):
                if isinstance(t, list) and len(t) >= 4 and isint(t[0]) and all(num(v) for v in t[1:4]):
                    new = [t[0], round(t[1], 2), round(t[2], 2), int(t[3]), t[4] if len(t) > 4 and isint(t[4]) else -1]
                    if len(t) > 5 and isint(t[5]): new.append(t[5])          # v2.1: items in the tote (stock)
                    old = self.totes.get(t[0])
                    if old != new:
                        self.totes[t[0]] = new; self._d_totes.add(t[0])
                        if old and old[3] == 5 and new[3] != 5 and t[0] >= 5000 and t[0] in self.bins:
                            self.bins[t[0]] = []; self._d_bins.add(t[0])     # a shipped order tote comes back empty
            if len(self.totes) > 5000:
                for key in list(self.totes)[:1000]:
                    del self.totes[key]
        elif k == "joints" and isint(m.get("cell")) and 0 <= m["cell"] < 16:
            self.joints[m["cell"]] = {"q": m.get("q"), "grip": m.get("grip"), "tool": m.get("tool"), "rx": rx}
            sv = m.get("servo")                    # owner Dec 14: the six servo pulses the QNX arm process drives (--servo-out)
            if isinstance(sv, list) and len(sv) == 6 and all(isint(x) and 0 <= x < 4096 for x in sv):
                self.joints[m["cell"]]["servo"] = sv
                self.joints[m["cell"]]["servo_mode"] = "i2c" if m.get("servo_mode") == "i2c" else "dry"
            self._d_joints.add(m["cell"])
        elif k == "metric":
            self.metric = {kk: vv for kk, vv in m.items() if kk not in ("t", "src", "k")}
            self._d_metric = True
        elif k == "person":
            if num(m.get("stop_at_m")) and m["stop_at_m"] > 0:
                self.person_stop = m["stop_at_m"]                 # the distance the brain stops robots at (drawn as the ring)
            if num(m.get("x")) and num(m.get("y")):
                self.person = [round(m["x"], 3), round(m["y"], 3)]; self.person_rx = rx
        elif k == "map":
            self._apply_map(m)
        elif k == "skus" and isinstance(m.get("skus"), list):
            cur = {x.get("sku"): x for x in (self.skus or []) if isinstance(x, dict)}
            for x in m["skus"][:256]:
                if isinstance(x, dict) and isint(x.get("sku")):
                    cur[x["sku"]] = x
            self.skus = [cur[kk] for kk in sorted(cur)][:256]; self._d_skus = True
            if isinstance(m.get("tote"), (list, dict)):
                self.tote_size = m["tote"]                 # [sx,sy,sz] or {"stock":[..],"order":[..]} (v2.0)
            if num(m.get("zfloor")):
                self.zfloor = m["zfloor"]                  # tote inner floor height on a robot (v2.0a)
        elif k == "attach" and isint(m.get("cell")) and isint(m.get("item")):
            src_items = self.bins.get(m.get("tote")) or []
            self.held_items[m["cell"]] = next((it for it in src_items if isinstance(it, list) and it and it[0] == m["item"]), None)
        elif k == "release" and isint(m.get("cell")) and isint(m.get("tote")) and isint(m.get("slot")) and m["slot"] >= 0:
            # the world stops tracking an item once it is placed in an order tote (worldsim do_place), so the order tote's
            # contents are kept here from the releases: the taught 3 x 2 slot grid at 0.12 m (worldsim/cell.c), layers above
            it = self.held_items.pop(m["cell"], None); sl = m["slot"]
            sx, sy, sz = (it[6], it[7], it[8]) if it and len(it) > 8 and all(num(v) for v in it[6:9]) else (0.08, 0.08, 0.05)
            lst = self.bins.get(m["tote"]) or []
            if not any(isinstance(x, list) and x and x[0] == m.get("item") for x in lst):
                lst = lst + [[m.get("item"), m.get("kind") or (it[1] if it else ""), round(((sl % 3) - 1) * 0.12, 3),
                              round((((sl // 3) % 2) - 0.5) * 0.12, 3), round((sl // 6) * sz, 3), 0.0, sx, sy, sz, 0.0, "placed"]]
                self.bins[m["tote"]] = lst; self.bins.move_to_end(m["tote"]); self._d_bins.add(m["tote"])
        elif k == "bin" and isint(m.get("tote")):
            its = m.get("items") if isinstance(m.get("items"), list) else []
            if isint(m.get("parts")) and m["parts"] > 1 and isint(m.get("part")) and m["part"] > 0 and m["tote"] in self.bins:
                its = (self.bins[m["tote"]] + its)[-200:]      # a bin over 10 items comes in parts: part 0 starts the list
            self.bins[m["tote"]] = its
            self.bins.move_to_end(m["tote"]); self._d_bins.add(m["tote"])
            while len(self.bins) > 4000:                    # every stock tote's latest contents, for viewers who join later
                old, _ = self.bins.popitem(last=False); self._d_bins.discard(old)
        if k == "help" and isint(m.get("req")):
            if "resolved" in m:
                if self.helps.pop(m["req"], None) is not None:
                    self._d_helps = True
            else:
                self.helps[m["req"]] = {kk: vv for kk, vv in m.items() if kk not in ("src", "k")}
                self._d_helps = True
                if len(self.helps) > 32:
                    del self.helps[min(self.helps)]
        try:
            self.stats.apply(m, k, src, rx)
        except Exception as e:                                # statistics must never stop the feed
            STATS["stats_error"] += 1
        if k == "scenario" and src == "brain":
            self.scn_reply = m
        if k == "route" and isint(m.get("robot")) and isinstance(m.get("path"), list):
            self.routes[m["robot"]] = {"path": m["path"][:400], "rx": rx, "detour": bool(m.get("detour")), "around": m.get("around") if isint(m.get("around")) else None}; self._d_routes.add(m["robot"])
        if k == "trace":
            key = ("r%d" % m["robot"]) if isint(m.get("robot")) else ("c%d" % m["cell"]) if isint(m.get("cell")) else None
            if key:
                tr = {kk: vv for kk, vv in m.items() if kk not in ("t",)}
                lst = self.traces.setdefault(key, []); lst.append(tr); self._new_traces.append(tr)
                if len(self._new_traces) > 200: del self._new_traces[:100]
                if len(lst) > 12: del lst[:len(lst) - 12]
        if k == "watch":
            key = ("r%d" % m["robot"]) if isint(m.get("robot")) else ("c%d" % m["cell"]) if isint(m.get("cell")) else None
            if key:
                self.watch[key] = m; self._new_watch[key] = m
            return                                 # watch lines go only to the viewers focused on that robot/cell
        if k == "vision" and isint(m.get("cell")):
            self.vision[m["cell"]] = m
        if k == "loop" and isint(m.get("cell")):
            self.loop[m["cell"]] = m
        if src == "agent" and k in ("case", "say") and m.get("case") is not None:
            # live-floor cases the ops agents work (Fable's ops watcher): kept so a viewer who joins later sees every case so far
            cid = str(m["case"])[:64]; c = self.cases.get(cid)
            if c is None:
                c = self.cases[cid] = {"events": [], "say": []}
                while len(self.cases) > 40:
                    self.cases.pop(next(iter(self.cases)))
            keep = {kk: vv for kk, vv in m.items() if kk not in ("t",)}
            if k == "case":
                c["events"] = (c["events"] + [keep])[-60:]
            else:
                c["say"] = (c["say"] + [keep])[-300:]
        if k in ("adapt", "start", "gate", "deploy", "rollback", "order", "skill", "pick") and self._agent(m):
            self._d_agent = True
        if k in EVENT_KINDS or (k == "trace" and (src == "cell" or m.get("ev") in NOTABLE_BRAIN_TRACE)):
            self._events.append(m)          # notable decisions go to every viewer (Director captions); the rest only to focus
            if len(self._events) > 400:
                del self._events[:200]

    def _apply_map(self, m):
        parts = m.get("parts", 1); part = m.get("part", 0)
        if not (isint(parts) and isint(part) and 1 <= parts <= 64 and 0 <= part < parts):
            return
        if self.map_parts.get("_parts") != parts or self.map_parts.get("_t") != m.get("t"):
            self.map_parts = {"_parts": parts, "_t": m.get("t")}     # parts of one send share "t" (v1.2)
        self.map_parts[part] = m
        if all(i in self.map_parts for i in range(parts)):
            full = {}
            rows = []
            for i in range(parts):
                p = self.map_parts[i]
                for kk, vv in p.items():
                    if kk == "cells" and isinstance(vv, list):
                        full["cells"] = full.get("cells", []) + vv        # cells may come four per part (part 0 = metadata only)
                    elif kk not in ("t", "src", "k", "rows", "part", "parts", "rx"):
                        full[kk] = vv
                if isinstance(p.get("rows"), list):
                    rows.extend(str(r) for r in p["rows"])
            full["rows"] = rows
            if not (isint(full.get("w")) and isint(full.get("h")) and 1 <= full["w"] <= 512 and 1 <= full["h"] <= 512):
                return
            if full != self.map:
                self.map = full; self.map_ver += 1; self._d_map = True
            self.map_parts = {}

    def load(self, snap):
        """Restore from a snapshot made by snapshot() (replay seek)."""
        self.__init__()
        self.map = snap.get("map"); self.robots = {r[0]: r for r in snap.get("robots", [])}
        self.totes = {t[0]: t for t in snap.get("totes", [])}
        self.bins = collections.OrderedDict((int(kk), vv) for kk, vv in snap.get("bins", {}).items())
        self.skus = snap.get("skus"); self.joints = {int(kk): vv for kk, vv in snap.get("joints", {}).items()}
        self.vision = {int(kk): vv for kk, vv in snap.get("vision", {}).items()}
        self.loop = {int(kk): vv for kk, vv in snap.get("loop", {}).items()}
        self.metric = snap.get("metric"); self.helps = {h["req"]: h for h in snap.get("helps", [])}
        self.cases = collections.OrderedDict(json.loads(json.dumps(snap.get("cases") or {})))
        if snap.get("agent"): self.agent = json.loads(json.dumps(snap["agent"]))
        self.routes = {int(kk): vv for kk, vv in (snap.get("routes") or {}).items()}
        self.traces = json.loads(json.dumps(snap.get("traces") or {}))
        p = snap.get("person"); self.person = p[:2] if p else None; self.person_rx = p[2] if p else 0
        self.rx = snap.get("rx", 0); self.t0 = snap.get("run_t0", 0)

    # --- output
    def _person_out(self):
        if self.person and self.rx - self.person_rx < 1_000_000_000:
            return [self.person[0], self.person[1], self.person_rx]
        return None

    def snapshot(self, events=None):
        return {"rx": self.rx, "run_t0": self.t0, "tote_size": self.tote_size, "skus_meta": {"zfloor": self.zfloor}, "map": self.map, "robots": list(self.robots.values()), "totes": list(self.totes.values()),
                "bins": {str(kk): vv for kk, vv in self.bins.items()}, "skus": self.skus,
                "joints": {str(kk): vv for kk, vv in self.joints.items()},
                "vision": {str(kk): vv for kk, vv in self.vision.items()},
                "loop": {str(kk): vv for kk, vv in self.loop.items()}, "metric": self.metric,
                "helps": list(self.helps.values()), "person": self._person_out(), "person_stop_at": getattr(self, "person_stop", None), "ev": events or [], "agent": self.agent, "cases": self.cases}

    def clear_dirty(self):
        self._d_robots.clear(); self._d_rstate.clear(); self._d_totes.clear(); self._d_bins.clear(); self._d_joints.clear()
        self._d_map = self._d_metric = self._d_helps = self._d_skus = self._d_agent = False
        self._events = []

    def take_batch(self, robots=True, focus_data=False):
        """robots=False keeps robot changes for a later batch (the feed sends poses at --robot-hz).
        Poses go as "rp": flat [id, x cm, y cm, heading centi-rad, ...]; state/tote only when they changed, as "rs"."""
        b = {"rx": self.rx}
        if self._d_map: b["map"] = self.map
        if robots and self._d_robots:
            rp = []
            for i in self._d_robots:
                r = self.robots.get(i)
                if r:
                    rp += [i, int(round(r[1] * 100)), int(round(r[2] * 100)), int(round(r[3] * 100))]
            b["rp"] = rp
            if self._d_rstate:
                b["rs"] = [[i, self.robots[i][4], self.robots[i][5]] for i in self._d_rstate if i in self.robots]
        d_robots, d_rstate = (set(), set()) if robots else (set(self._d_robots), set(self._d_rstate))
        if self._d_totes: b["totes"] = [self.totes[i] for i in self._d_totes if i in self.totes]
        if self._d_bins: b["bins"] = {str(i): self.bins[i] for i in self._d_bins if i in self.bins}
        if self._d_joints: b["joints"] = {str(i): self.joints[i] for i in self._d_joints}
        if self._d_metric: b["metric"] = self.metric
        if self._d_helps: b["helps"] = list(self.helps.values())
        if self._d_skus: b["skus"] = self.skus; b["tote_size"] = self.tote_size; b["skus_meta"] = {"zfloor": self.zfloor}
        if self._d_agent: b["agent"] = self.agent
        if focus_data:                          # replay: one viewer per stream, so it gets every route and trace
            if self._d_routes: b["routes"] = {str(i): self.routes[i] for i in self._d_routes if i in self.routes}
            if self._new_traces: b["tr"] = self._new_traces[-100:]
            if self._new_watch: b["wl"] = list(self._new_watch.values())
        self._d_routes = set(); self._new_traces = []; self._new_watch = {}
        if self._events: b["ev"] = self._events[-120:]
        b["person"] = self._person_out()
        if getattr(self, "person_stop", None): b["person_stop_at"] = self.person_stop
        self.clear_dirty()
        self._d_robots, self._d_rstate = d_robots, d_rstate
        return b


def sse(event, obj):
    return ("event: %s\ndata: %s\n\n" % (event, json.dumps(obj, separators=(",", ":")))).encode()


# ====================================================================== run folder + log
class Run:
    def __init__(self):
        self.id = None; self.dir = None; self.f = None
        self.lock = threading.Lock()
        self.open(A.run_id, A.label)

    def open(self, rid, label):
        """Start a run folder (at hub start, and on every scenario change) and point runs/current at it."""
        with self.lock:
            if self.f:
                self.f.close(); self.f = None
            self.lines = 0; self.bytes = 0; self.target = None
            self.started = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime())
            if A.no_log:
                return
            rid = rid or time.strftime("%Y%m%d-%H%M%S") + ("-" + label if label else "")
            if not RUN_RE.match(rid):
                sys.exit("bad run id %r (YYYYMMDD-HHMMSS[-label])" % rid)
            base, n = rid, 2
            while os.path.exists(os.path.join(A.runs, rid)):
                rid = "%s_%d" % (base, n) if len(base) > 15 else "%s-r%d" % (base, n); n += 1
            self.open_dir(rid)

    def open_dir(self, rid):
        self.id = rid
        os.makedirs(A.runs, exist_ok=True)
        self.dir = os.path.join(A.runs, rid)
        os.makedirs(os.path.join(self.dir, "frames"), exist_ok=True)
        cur = os.path.join(A.runs, "current"); tmp = cur + ".tmp%d" % os.getpid()
        os.symlink(rid, tmp); os.replace(tmp, cur)
        self.f = open(os.path.join(self.dir, "telemetry.jsonl"), "ab", buffering=1 << 16)
        self.write_meta(locked=True)
        log("run", rid, "->", self.dir)

    def append(self, line):
        with self.lock:
            if self.f:
                self.f.write(line); self.lines += 1; self.bytes += len(line)

    def flush(self):
        with self.lock:
            if self.f:
                self.f.flush()

    def write_meta(self, locked=False):
        if not self.dir:
            return
        if not locked:
            with self.lock:
                return self.write_meta(locked=True)
        meta = {"run_id": self.id, "started_utc": self.started, "hub": VERSION, "target": self.target, "targets": getattr(self, "targets", []), "scenario": self.scenario,
                "lines": self.lines, "bytes": self.bytes, "udp": "%s:%d" % (A.udp_bind, A.udp_port),
                "cmd": "%s:%d" % CMD_ADDR, "updated_utc": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
                "note": "rx = hub CLOCK_MONOTONIC ns at receive; t = sender clock. op cmd lines are the commands the hub forwarded."}
        tmp = os.path.join(self.dir, "meta.json.tmp")
        with open(tmp, "w") as fh:
            json.dump(meta, fh, indent=1)
        os.replace(tmp, os.path.join(self.dir, "meta.json"))


Run.scenario = None
RUN = Run()
LIVE = Floor()
LIVE_LOCK = threading.Lock()
STATS = collections.Counter()


# ====================================================================== clients (SSE)
class Client:
    def __init__(self, ip):
        self.ip = ip; self.q = queue.Queue(maxsize=64); self.dead = False
        self.cid = secrets.token_urlsafe(12); self.focus = None; self.focus_t = 0.0; self.watch_sent = None; self.focus_sent = None


class Clients:
    def __init__(self):
        self.lock = threading.Lock(); self.live = set(); self.per_ip = collections.Counter(); self.replays = 0

    def add(self, c, replay=False):
        with self.lock:
            if self.per_ip[c.ip] >= A.max_sse_ip:
                return "too many streams from your address"
            if replay:
                if self.replays >= A.max_replays:
                    return "too many replays right now"
                self.replays += 1
            else:
                if len(self.live) >= A.max_sse:
                    return "too many viewers right now"
                self.live.add(c)
            self.per_ip[c.ip] += 1
            return None

    def by_cid(self, cid):
        with self.lock:
            return next((c for c in self.live if c.cid == cid), None)

    def remove(self, c, replay=False):
        with self.lock:
            if replay:
                self.replays -= 1
            else:
                self.live.discard(c)
            self.per_ip[c.ip] -= 1
            if self.per_ip[c.ip] <= 0:
                del self.per_ip[c.ip]

    def broadcast(self, data):
        with self.lock:
            cl = list(self.live)
        for c in cl:
            if c.dead:
                continue
            try:
                c.q.put_nowait(data)
            except queue.Full:
                c.dead = True; STATS["sse_dropped_slow"] += 1


CLIENTS = Clients()


# ====================================================================== UDP in
def udp_loop(bind_addr):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4 << 20)
    s.bind((bind_addr, A.udp_port))
    log("telemetry UDP on %s:%d" % (bind_addr, A.udp_port))
    while True:
        data, addr = s.recvfrom(2048)
        rx = time.monotonic_ns()
        if len(data) > 1400:
            STATS["udp_too_big"] += 1; continue
        try:
            m = json.loads(data)
        except ValueError:
            STATS["udp_bad_json"] += 1; continue
        if not isinstance(m, dict) or not isinstance(m.get("k"), str) or not isinstance(m.get("src"), str) or "t" not in m:
            STATS["udp_bad_keys"] += 1; continue
        m["rx"] = rx
        ingest(m)


def ingest(m):
    line = (json.dumps(m, separators=(",", ":")) + "\n").encode()
    RUN.append(line)
    STATS["lines"] += 1
    with LIVE_LOCK:
        LIVE.apply(m)
        if m.get("k") == "map" and LIVE.map and LIVE.map.get("target") != RUN.target:
            RUN.target = LIVE.map.get("target")
            if not hasattr(RUN, "targets"): RUN.targets = []
            if RUN.target and RUN.target not in RUN.targets: RUN.targets.append(RUN.target)    # every platform this run saw, in order
            RUN.write_meta()


OUT = {"bytes": 0, "rate": 0.0, "lock": threading.Lock()}       # bytes written to all streams; rate in bytes/s


def count_out(n):
    with OUT["lock"]:
        OUT["bytes"] += n


# ---- v1.8 watches: at most 4 robots/cells watched at once across all viewers; the oldest focus is dropped
WATCH = {"active": collections.OrderedDict(), "max": 4}       # key "r7"/"c1" -> last time we told the brain


def watch_cmd(key, on):
    ent = {"robot": int(key[1:])} if key[0] == "r" else {"cell": int(key[1:])}
    forward(dict({"cmd": "watch", "on": on}, **ent), "hub-watch")


def focus_payload(key):
    """(version, data): the focused robot's or cell's recent decisions and planned route (LIVE_LOCK held)."""
    tr = LIVE.traces.get(key, [])
    rt = LIVE.routes.get(int(key[1:])) if key[0] == "r" else None
    ver = (tr[-1].get("rx") if tr else 0, rt.get("rx") if rt else 0)
    return ver, {"focus": key, "traces": tr, "route": rt}


def watch_tick():
    now = time.monotonic()
    with CLIENTS.lock:
        clients = [c for c in CLIENTS.live if not c.dead]
    wanted = collections.OrderedDict()
    for c in sorted(clients, key=lambda c: c.focus_t):
        if c.focus:
            wanted.setdefault(c.focus, c.focus_t)
    keys = list(wanted)[-WATCH["max"]:]                      # newest 4 focuses win
    for k in list(WATCH["active"]):
        if k not in keys:
            del WATCH["active"][k]; watch_cmd(k, False)
    for k in keys:
        if k not in WATCH["active"] or now - WATCH["active"][k] > 20:
            WATCH["active"][k] = now; watch_cmd(k, True)        # keep-alive every 20 s (the brain ends a watch after 60 s)
    with LIVE_LOCK:
        latest = dict(LIVE.watch)
        focus_latest = {}
        for c in clients:
            if c.focus and c.focus not in focus_latest:
                focus_latest[c.focus] = focus_payload(c.focus)
    for c in clients:
        if not c.focus:
            continue
        if c.focus not in WATCH["active"]:
            fd = focus_latest.get(c.focus)
            if fd and fd[0] != c.focus_sent:
                c.focus_sent = fd[0]
                try: c.q.put_nowait(sse("f", fd[1]))
                except queue.Full: c.dead = True
            if c.watch_sent != "dropped":
                c.watch_sent = "dropped"
                try: c.q.put_nowait(sse("wd", {"focus": c.focus, "why": "4 robots or cells are already being watched; the oldest focus was dropped"}))
                except queue.Full: c.dead = True
            continue
        fd = focus_latest.get(c.focus)
        if fd and fd[0] != c.focus_sent:
            c.focus_sent = fd[0]
            try: c.q.put_nowait(sse("f", fd[1]))
            except queue.Full: c.dead = True
        m = latest.get(c.focus)
        if m and m.get("rx") != c.watch_sent:
            c.watch_sent = m.get("rx")
            try: c.q.put_nowait(sse("w", m))
            except queue.Full: c.dead = True


OVERLAP = {"n": 0, "run": None}


def overlap_check():
    """Two robots, or two totes off the robots, drawn in one place = a telemetry problem: log examples for the team
    (hub/logs/overlaps.jsonl, at most 40 per run) instead of hiding it. The page draws one of them, never a pile."""
    if OVERLAP["run"] != RUN.id:
        OVERLAP.update(n=0, run=RUN.id)
    if OVERLAP["n"] >= 40:
        return
    with LIVE_LOCK:
        robots = [r for r in LIVE.robots.values() if r[4] != 5]
        totes = [t for t in LIVE.totes.values() if t[3] != 1]
        rx = LIVE.rx
    found = []
    # drawn footprints (v2.0): robots 0.70 x 0.55 along their heading; stock totes 0.60 x 0.40, order totes 0.40 x 0.30,
    # axis-aligned when not on a robot. Any two intersecting footprints = an example for the team.
    rects = [("robot", r[0], r[1], r[2], 0.70, 0.55, r[3]) for r in robots]
    for t in totes:
        if t[3] == 0:
            continue                                          # rack slots are checked by the brain's own layout
        w, h = (0.40, 0.30) if t[0] >= 5000 else (0.60, 0.40)
        rects.append(("tote", t[0], t[1], t[2], w, h, 0.0))
    def corners(R):
        _, _, x, y, w, h, a = R; c, s_ = math.cos(a), math.sin(a)
        return [(x + c * dx * w / 2 - s_ * dy * h / 2, y + s_ * dx * w / 2 + c * dy * h / 2) for dx, dy in ((1, 1), (-1, 1), (-1, -1), (1, -1))]
    def overlap(A, B):
        ca, cb = corners(A), corners(B)
        for poly in (ca, cb):
            for i in range(4):
                ex, ey = poly[(i + 1) % 4][0] - poly[i][0], poly[(i + 1) % 4][1] - poly[i][1]
                nx, ny = -ey, ex
                pa = [nx * px + ny * py for px, py in ca]; pb = [nx * px + ny * py for px, py in cb]
                if max(pa) < min(pb) - 1e-6 or max(pb) < min(pa) - 1e-6:
                    return False
        return True
    grid = {}
    for R in rects:
        grid.setdefault((int(R[2] // 1.0), int(R[3] // 1.0)), []).append(R)
    seen = set()
    for (gx, gy), lst in grid.items():
        near = [o for dx in (-1, 0, 1) for dy in (-1, 0, 1) for o in grid.get((gx + dx, gy + dy), [])]
        for A in lst:
            for B in near:
                key = tuple(sorted([(A[0], A[1]), (B[0], B[1])]))
                if A is B or key in seen:
                    continue
                seen.add(key)
                if A[0] == "tote" and B[0] == "robot" or A[0] == "robot" and B[0] == "tote":
                    continue                                  # a tote on/at a robot's dock sits on the robot by design
                if overlap(A, B):
                    found.append({"what": "%s %s and %s %s footprints intersect" % (A[0], A[1], B[0], B[1]),
                                  "a": [round(v, 3) if isinstance(v, float) else v for v in A], "b": [round(v, 3) if isinstance(v, float) else v for v in B]})
    if not found:
        return
    os.makedirs(os.path.join(HERE, "logs"), exist_ok=True)
    with open(os.path.join(HERE, "logs", "overlaps.jsonl"), "a") as fh:
        for f in found[:3]:
            OVERLAP["n"] += 1
            fh.write(json.dumps(dict(f, run=RUN.id, rx=rx, count_now=len(found))) + "\n")
    STATS["overlaps_seen"] += len(found)


def broadcaster():
    last_flush = last_meta = last_meter = last_overlap = time.monotonic(); tick = 0
    every = max(1, round(10 / max(0.5, A.robot_hz)))
    while True:
        time.sleep(0.1)
        tick += 1
        with LIVE_LOCK:
            b = LIVE.take_batch(robots=(tick % every == 0))
        b["now"] = time.monotonic_ns()
        b["scn_wait"] = max(0, math.ceil(A.scenario_cooldown_s - (time.monotonic() - SCN["last"])))
        CLIENTS.broadcast(sse("b", b))
        watch_tick()
        now = time.monotonic()
        if now - last_flush > 0.5:
            RUN.flush(); last_flush = now
        if now - last_meta > 10:
            RUN.write_meta(); last_meta = now
        if now - last_overlap >= 2.0:
            last_overlap = now; overlap_check()
            stats_n = getattr(broadcaster, "n", 0) + 1; broadcaster.n = stats_n
            with LIVE_LOCK:
                so = LIVE.stats.out(heat=(stats_n % 5 == 1))
            CLIENTS.broadcast(sse("stats", so))
        if now - last_meter >= 1.0:
            with OUT["lock"]:
                n, OUT["bytes"] = OUT["bytes"], 0
            OUT["rate"] = 0.7 * OUT["rate"] + 0.3 * n / (now - last_meter); last_meter = now
        person_timer_check()


# ====================================================================== commands
class Bucket:
    def __init__(self, rate, burst):
        self.rate, self.burst = rate, burst; self.v = {}

    def take(self, key):
        now = time.monotonic()
        tok, t = self.v.get(key, (self.burst, now))
        tok = min(self.burst, tok + (now - t) * self.rate)
        if tok < 1:
            self.v[key] = (tok, now); return False
        self.v[key] = (tok - 1, now)
        if len(self.v) > 20000:
            self.v.clear()
        return True


# per IP and global, per command
LIMITS = {
    "order":       (Bucket(1 / 5, 2), Bucket(1.0, 3)),
    "kill":        (Bucket(1 / 15, 1), Bucket(1 / 4, 1)),
    "person":      (Bucket(1 / 10, 2), Bucket(1 / 3, 2)),
    "help_answer": (Bucket(1.0, 3), Bucket(5.0, 5)),
    "pause":       (Bucket(1.0, 3), Bucket(1.0, 3)),
    "rate":        (Bucket(1.0, 3), Bucket(1.0, 3)),
    "scenario":    (Bucket(1 / 30, 1), Bucket(1.0, 2)),
    "hold":        (Bucket(1 / 15, 1), Bucket(1 / 4, 1)),      # per-unit controls: the same visitor limits as kill
    "park":        (Bucket(1 / 15, 1), Bucket(1 / 4, 1)),
    "cell":        (Bucket(1 / 15, 1), Bucket(1 / 4, 1)),
    "skill":       (Bucket(1 / 15, 1), Bucket(1 / 4, 1)),
    "reset":       (Bucket(1 / 60, 1), Bucket(1 / 60, 1)),     # Start over: one per 60 s for everyone (Fable Dec 13)
    "start":       (Bucket(1 / 10, 1), Bucket(1 / 5, 1)),      # Start work after a Start over (owner Dec 13)
}
CLIENT_STAT_BUCKET = Bucket(1 / 120, 2)
FOCUS_BUCKET = Bucket(2.0, 6)
SRC_RE = re.compile(r"^(brain/src|cell/src|common)/[A-Za-z0-9_]{1,40}\.[ch]$")
SRC_DENY = {"cell/src/grasp_net_weights.h"}                   # generated weights, not code a visitor can read
CLIENT_STAT_LOCK = threading.Lock()
CMD_SOCK = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
CMD_LOCK = threading.Lock()
PERSON = {"on_by_visitor": 0.0}
SCN = {"last": -1e9}                           # monotonic time of the last visitor scenario change
ANSWERED = collections.OrderedDict()           # req -> by (first answer wins)


def forward(sent, by):
    """Send one validated command to the brain and log it as an op cmd line."""
    data = json.dumps(sent, separators=(",", ":")).encode()
    with CMD_LOCK:
        try:
            CMD_SOCK.sendto(data, CMD_ADDR)
            err = None
        except OSError as e:
            err = str(e)
    ingest({"t": time.monotonic_ns(), "src": "op", "k": "cmd", "sent": sent, "by": by, **({"err": err} if err else {})})
    STATS["cmd_" + sent["cmd"]] += 1
    return err


def start_scenario(sent, who):
    """v1.3: the same object to the brain and to worldsim, then a new run folder; every viewer gets a fresh snapshot."""
    data = json.dumps(sent, separators=(",", ":")).encode()
    err = None
    with CMD_LOCK:
        for addr in (CMD_ADDR, WORLD_ADDR):
            try:
                CMD_SOCK.sendto(data, addr)
            except OSError as e:
                err = str(e)
    line = {"t": time.monotonic_ns(), "src": "op", "k": "cmd", "sent": sent, "by": who, "ends_run": True}
    ingest(line)
    RUN.flush()
    RUN.scenario = sent["name"]
    RUN.open("", sent["name"])
    with LIVE_LOCK:
        LIVE.__init__()
    line2 = dict(line); line2.pop("ends_run"); line2["starts_run"] = True; line2["t"] = time.monotonic_ns()
    ingest(line2)
    with LIVE_LOCK:
        snap = LIVE.snapshot(events=[dict(line2, rx=LIVE.rx)]); LIVE.clear_dirty()
    snap["now"] = time.monotonic_ns(); snap["run"] = RUN.id; snap["mode"] = "live"
    CLIENTS.broadcast(sse("snap", snap))
    STATS["cmd_scenario"] += 1
    log("scenario", sent["name"], "robots", sent["robots"], "seed", sent["seed"], "-> run", RUN.id)
    return err


def person_timer_check():
    t = PERSON["on_by_visitor"]
    if t and time.monotonic() - t > A.person_auto_off_s:
        PERSON["on_by_visitor"] = 0.0
        forward({"cmd": "person", "on": False, "by": "hub-timer"}, "hub-timer")


def validate(body, operator):
    """-> (sent dict, None) or (None, (http code, error))."""
    c = body.get("cmd")
    with LIVE_LOCK:
        mp = LIVE.map or {}
        nrob = mp.get("robots") if isint(mp.get("robots")) else (max(LIVE.robots) + 1 if LIVE.robots else 0)
        nsku = mp.get("skus") if isint(mp.get("skus")) else 24
        robot_state = {i: r[4] for i, r in LIVE.robots.items()}
        helps = dict(LIVE.helps)
        w, h = mp.get("w", 0), mp.get("h", 0)
        supported = mp.get("commands") if isinstance(mp.get("commands"), list) else []
        ncell = len(mp.get("cells") or [])
    if c == "start":
        # Start work (visitors too): robots parked after a Start over leave parking; only once the brain lists the command
        if "start" not in supported and not operator:
            return None, (409, "not supported by this brain yet")
        return {"cmd": "start"}, None
    if c == "reset":
        # Start over (visitors too): robots return to parking and the brain restarts; only once the brain lists the command
        if "reset" not in supported and not operator:
            return None, (409, "not supported by this brain yet")
        return {"cmd": "reset"}, None
    if c == "skill":
        # per product (CONTRACT v1.6): {"cmd":"skill","kind":K,"name":"K_vN"}, "" = built-in. Only a skill that was
        # deployed (its source is in skills/) can be chosen.
        if not operator:                                   # operator only (CONTRACT v1.6, Fable Dec 13): it changes what code runs
            return None, (403, "operator only")
        kind, name = body.get("kind"), body.get("name")
        if not (isinstance(kind, str) and re.match(r"^[a-z][a-z0-9_]{0,31}$", kind)):
            return None, (400, "kind: a product kind")
        if not (name == "" or (isinstance(name, str) and re.match(r"^[a-z][a-z0-9_]{0,31}_v[0-9]{1,4}$", name) and name.rsplit("_v", 1)[0] == kind)):
            return None, (400, 'name: "" (built-in) or <kind>_v<N>')
        if name and not os.path.isfile(os.path.join(A.skills, name + ".c")):
            return None, (409, "no deployed skill " + name)
        return {"cmd": "skill", "kind": kind, "name": name}, None
    if c in ("hold", "park", "cell"):
        # per-unit controls (Fable Dec 13): accepted only once the brain lists the command in brain map "commands"
        if c not in supported and not operator:          # local operator tools may try it before the brain lists it
            return None, (409, "not supported by this brain yet")
        if c == "cell":
            cl = body.get("cell")
            if not (isint(cl) and 0 <= cl < max(ncell, 1)):
                return None, (400, "cell: 0..%d" % (ncell - 1))
            out = {"cmd": "cell", "cell": cl}
            if "pause" in body:
                if not isinstance(body["pause"], bool):
                    return None, (400, "pause: true|false")
                out["pause"] = body["pause"]
            elif "tool" in body:
                if body["tool"] not in ("suction", "fingers"):
                    return None, (400, "tool: suction | fingers")
                out["tool"] = body["tool"]
            else:
                return None, (400, "cell: pause | tool")
            return out, None
        r = body.get("robot")
        if not (isint(r) and 0 <= r < max(nrob, 1)):
            return None, (400, "robot: 0..%d" % (nrob - 1))
        if c == "hold":
            if not isinstance(body.get("on"), bool):
                return None, (400, "on: true|false")
            return {"cmd": "hold", "robot": r, "on": body["on"]}, None
        return {"cmd": "park", "robot": r}, None
    if c == "order":
        ln = body.get("lines")
        if not (isinstance(ln, list) and 1 <= len(ln) <= 6 and all(isint(s) and 0 <= s < nsku for s in ln)):
            return None, (400, "lines: 1..6 SKU numbers, 0..%d" % (nsku - 1))
        return {"cmd": "order", "lines": ln}, None
    if c == "kill":
        r = body.get("robot")
        if not (isint(r) and 0 <= r < max(nrob, 1)):
            return None, (400, "robot: 0..%d" % (nrob - 1))
        if robot_state.get(r) == 5:
            return None, (409, "robot %d is already down" % r)
        return {"cmd": "kill", "robot": r}, None
    if c == "person":
        on = body.get("on")
        if not isinstance(on, bool):
            return None, (400, "on: true|false")
        s = {"cmd": "person", "on": on}
        if on and "x" in body:
            x, y = body.get("x"), body.get("y")
            if not (num(x) and num(y) and 0 <= x <= w * 0.5 and 0 <= y <= h * 0.5):
                return None, (400, "x,y: floor metres")
            s["x"], s["y"] = round(x, 3), round(y, 3)
        return s, None
    if c == "help_answer":
        req, x, y = body.get("req"), body.get("x"), body.get("y")
        if not isint(req) or req not in helps:
            return None, (409, "that help request is closed")
        if req in ANSWERED:
            return None, (409, "already answered by someone else")
        hp = helps[req]
        try:
            x0, y0, res, fw, fh = float(hp["x0"]), float(hp["y0"]), float(hp["res"]), int(hp["w"]), int(hp["h"])
        except (KeyError, TypeError, ValueError):
            return None, (409, "help request has no frame geometry")
        if not (num(x) and num(y) and x0 <= x <= x0 + fw * res and y0 <= y <= y0 + fh * res):
            return None, (400, "x,y must be inside the camera frame")
        return {"cmd": "help_answer", "req": req, "x": round(x, 4), "y": round(y, 4)}, None
    if c == "scenario":
        name, nr, seed, specs = body.get("name"), body.get("robots"), body.get("seed"), body.get("specs", {})
        if name not in SCENARIOS and not (isinstance(name, str) and USER_RE.match(name) and os.path.isfile(os.path.join(SCEN_DIR, name + ".map"))):
            return None, (400, "name: " + " | ".join(SCENARIOS) + " | a saved user_ floor")
        if not (isint(nr) and 4 <= nr <= 200):
            return None, (400, "robots: 4..200")
        if not (isint(seed) and 0 <= seed < 2 ** 31):
            return None, (400, "seed: 0..2^31-1")
        if not isinstance(specs, dict) or len(specs) > 16:
            return None, (400, "specs: object")
        out = {}
        for kk, vv in specs.items():
            if kk == "grasp":
                if vv not in ("rule", "net"):
                    return None, (400, "grasp: rule | net")
                out[kk] = vv
            elif kk == "human_assist":
                if not isinstance(vv, bool):
                    return None, (400, "human_assist: true | false")
                out[kk] = vv
            elif kk in SPECS:
                lo, hi = SPECS[kk]
                if not (num(vv) and lo <= vv <= hi):
                    return None, (400, "%s: %s..%s" % (kk, lo, hi))
                out[kk] = int(vv) if kk == "cells" else round(vv, 3)
            else:
                return None, (400, "unknown spec " + str(kk)[:32])
        return {"cmd": "scenario", "name": name, "robots": nr, "seed": seed, "specs": out}, None
    if c in ("pause", "rate"):
        if not operator:
            return None, (403, "operator only")
        if c == "pause":
            if not isinstance(body.get("on"), bool):
                return None, (400, "on: true|false")
            return {"cmd": "pause", "on": body["on"]}, None
        n = body.get("orders_per_min")
        if not (num(n) and 0 <= n <= 600):
            return None, (400, "orders_per_min: 0..600")
        return {"cmd": "rate", "orders_per_min": n}, None
    return None, (400, "unknown cmd")


# ====================================================================== replay
class RunIndex:
    """Keyframes of a recorded run: (rx, byte offset, snapshot, stats) every 5 s of rx. Built once, extended as the file grows.
    Every STATS_EVERY-th key also carries the ANALYZE aggregates (pickled Stats), so a seek keeps run totals."""
    STEP = 5_000_000_000
    STATS_EVERY = 6

    def __init__(self, rid):
        self.rid = rid; self.path = os.path.join(A.runs, rid, "telemetry.jsonl")
        self.floor = Floor(); self.off = 0; self.keys = []; self.t0 = None; self.t1 = None
        self.lock = threading.Lock(); self.next_key = None; self._n = 0
        self.ulog = {}                              # "r3" / "c1" -> [[rx, ev, why], ...]: every plain-word decision of that unit

    def extend(self):
        with self.lock:
            size = os.path.getsize(self.path)
            if size <= self.off:
                return
            with open(self.path, "rb") as f:
                f.seek(self.off)
                for line in f:
                    if not line.endswith(b"\n"):
                        break                       # partial last line of a live run
                    self.off += len(line)
                    try:
                        m = json.loads(line)
                    except ValueError:
                        continue
                    rx = m.get("rx")
                    if not isint(rx):
                        continue
                    if self.t0 is None:
                        self.t0 = rx; self.next_key = rx
                    if rx >= self.next_key:          # a seek only uses keys with the aggregates: keep the snapshot only there, compressed
                        if self._n % self.STATS_EVERY == 0:      # (an 8-hour shift: ~960 keys of a few tens of kB, not GBs)
                            snap = zlib.compress(json.dumps(self.floor.snapshot(), separators=(",", ":")).encode(), 6)
                            st = zlib.compress(pickle.dumps(self.floor.stats, protocol=4), 6)
                            self.keys.append((rx, self.off - len(line), snap, st))
                        self._n += 1
                        self.next_key = rx + self.STEP
                    if m.get("k") == "trace" and isinstance(m.get("why"), str):
                        u = ("r%d" % m["robot"]) if isint(m.get("robot")) else ("c%d" % m["cell"]) if isint(m.get("cell")) else None
                        if u and (u in self.ulog or len(self.ulog) < 400):
                            lst = self.ulog.setdefault(u, []); lst.append([rx, str(m.get("ev") or "")[:32], m["why"][:300]])
                            if len(lst) > 4000: del lst[:1000]
                    self.floor.apply(m); self.floor.clear_dirty()
                    self.t1 = rx

    def seek(self, rx):
        with self.lock:
            best = None
            for k in self.keys:
                if k[3] is None:
                    continue                        # only keys that carry the run's aggregates
                if k[0] <= rx:
                    best = k
                else:
                    break
            return best or (self.keys[0] if self.keys else None)


INDEXES = collections.OrderedDict()
INDEX_LOCK = threading.Lock()


def get_index(rid):
    with INDEX_LOCK:
        ix = INDEXES.get(rid)
        if ix is None:
            ix = INDEXES[rid] = RunIndex(rid)
            while len(INDEXES) > 4:
                INDEXES.popitem(last=False)
        INDEXES.move_to_end(rid)
    ix.extend()
    return ix


TARGET_RE = re.compile(rb'"target": ?"(qnx-[a-z0-9]+|linux)"')
RUN_TARGETS = {}                     # (run, size) -> platforms seen in its log, in order (for runs from before meta "targets")


def scan_targets(n, p, size):
    seen = []
    try:
        with open(p, "rb") as fh:
            tail = b""
            while True:
                b = fh.read(4 << 20)
                if not b:
                    break
                for mm in TARGET_RE.finditer(tail + b):
                    t = mm.group(1).decode()
                    if t not in seen:
                        seen.append(t)
                tail = b[-64:]
    except OSError:
        return
    RUN_TARGETS[(n, size)] = seen


def targets_of(n, p, meta):
    if meta.get("targets"):
        return meta["targets"]
    size = os.path.getsize(p)
    if (n, size) in RUN_TARGETS:
        return RUN_TARGETS[(n, size)]
    if not any(k[0] == n for k in RUN_TARGETS):          # first look: scan in the background, answer from meta for now
        RUN_TARGETS[(n, -1)] = None
        threading.Thread(target=scan_targets, args=(n, p, size), daemon=True).start()
    return [meta["target"]] if meta.get("target") else []


PUBLIC_RUNS = {"t": 0.0, "set": set()}
INDEX_BUILD = threading.Semaphore(1)
def public_run_ids():
    """security review Dec 14: the runs a visitor may open = the public list (cached 60 s)"""
    if time.monotonic() - PUBLIC_RUNS["t"] > 60:
        rs = [r for r in list_runs() if not re.search(r"stress|linux", r.get("run", ""), re.I) and r.get("target") != "linux" and "linux" not in (r.get("targets") or [])]
        PUBLIC_RUNS["set"] = set(r.get("run") for r in rs); PUBLIC_RUNS["t"] = time.monotonic()
    return PUBLIC_RUNS["set"]
def run_open_err(rid, local):
    """-> None when this requester may open run rid now, else an error string"""
    if local or rid == RUN.id:
        return None
    if rid not in public_run_ids():
        return "no such run"
    with INDEX_LOCK:
        known = rid in INDEXES
    if not known:
        if not INDEX_BUILD.acquire(blocking=False):
            return "busy: another recording is being opened, try again in a minute"
        try:
            get_index(rid)
        finally:
            INDEX_BUILD.release()
    return None
def list_runs():
    out = []
    try:
        names = sorted(os.listdir(A.runs), reverse=True)
    except OSError:
        return out
    for n in names[:200]:
        if not RUN_RE.match(n):
            continue
        p = os.path.join(A.runs, n, "telemetry.jsonl")
        if not os.path.isfile(p):
            continue
        meta = {}
        try:
            with open(os.path.join(A.runs, n, "meta.json")) as fh:
                meta = json.load(fh)
        except (OSError, ValueError):
            pass
        has_brain = False                      # runs with no brain data (e.g. a hub started before the brain) are not offered
        try:
            with open(p, "rb") as fh:
                has_brain = b'"k":"robots"' in fh.read(512 << 10)
        except OSError:
            pass
        if not has_brain and n != RUN.id:
            continue
        out.append({"run": n, "bytes": os.path.getsize(p), "target": meta.get("target"), "targets": targets_of(n, p, meta), "live": n == RUN.id, "has_brain": has_brain,
                    "started_utc": meta.get("started_utc")})
    return out


# ====================================================================== HTTP

# ====================================================================== "Design a floor" (SET UP): preview and run a user floor
GEN_FLOOR = os.path.join(VERRA, "brain", "tools", "gen_floor.py")
SCEN_DIR = os.path.join(VERRA, "brain", "scenarios")
ZONE_NAMES = ("STORAGE", "PICKING", "SHIPPING", "PARKING")
USER_RE = re.compile(r"^user_[a-z0-9]{6}$")
PREVIEW_BUCKET = Bucket(4.0, 8)


def floor_spec(body):
    """Validate a floor spec from the page -> (spec, None) or (None, reason)."""
    sp = body.get("spec") if isinstance(body, dict) else None
    if not isinstance(sp, dict):
        return None, "spec missing"
    w, h = sp.get("w"), sp.get("h")
    if not (isint(w) and isint(h) and 24 <= w <= 96 and 16 <= h <= 48):
        return None, "size: 24..96 x 16..48 cells"
    zones = sp.get("zones")
    if not (isinstance(zones, list) and 1 <= len(zones) <= 12):
        return None, "zones: 1..12 rectangles"
    zs = []
    for z in zones:
        if not isinstance(z, dict) or z.get("name") not in ZONE_NAMES:
            return None, "zone names: " + ", ".join(ZONE_NAMES)
        r = z.get("rect")
        if not (isinstance(r, list) and len(r) == 4 and all(isint(v) for v in r)):
            return None, "zone rect: [x0, y0, x1, y1] grid cells"
        x0, y0, x1, y1 = min(r[0], r[2]), min(r[1], r[3]), max(r[0], r[2]), max(r[1], r[3])
        if x0 < 1 or y0 < 1 or x1 > w - 2 or y1 > h - 2:
            return None, "zones must stay inside the walls"
        zs.append({"name": z["name"], "rect": [x0, y0, x1, y1]})
    for k, lo, hi in (("rack_depth", 1, 2), ("aisle", 1, 2), ("arms", 1, 8), ("robots", 4, 200)):
        if not (isint(sp.get(k)) and lo <= sp[k] <= hi):
            return None, "%s: %d..%d" % (k, lo, hi)
    if sp.get("rack_run") not in ("ns", "ew"):
        return None, "rack_run: ns | ew"
    names = [z["name"] for z in zs]
    for need in ("STORAGE", "PICKING", "SHIPPING"):
        if need not in names:
            return None, "Add a %s zone" % need.lower()
    return {"w": w, "h": h, "zones": zs, "rack_depth": sp["rack_depth"], "aisle": sp["aisle"], "rack_run": sp["rack_run"],
            "arms": sp["arms"], "robots": sp["robots"]}, None


def gen_has_spec():
    try:
        with open(GEN_FLOOR, errors="replace") as fh:
            return "--spec" in fh.read()
    except OSError:
        return False


def parse_map(text):
    """A .map file -> rows bottom-first (the page's convention), size, zones, counts."""
    w = h = 0; rows = []; zones = []; ingrid = False
    for line in text.splitlines():
        if ingrid:
            if line.strip():
                rows.append(line.rstrip("\n"))
            continue
        parts = line.split()
        if not parts or parts[0].startswith("#"):
            continue
        if parts[0] == "size":
            w, h = int(parts[1]), int(parts[2])
        elif parts[0] == "zone":
            try:
                zones.append({"name": " ".join(parts[1:-4]).upper(), "rect": [int(v) for v in parts[-4:]]})
            except ValueError:
                pass
        elif parts[0] == "grid":
            ingrid = True
    rows = rows[::-1]                                        # file is top row first
    flat = "".join(rows)
    counts = {"storage_bays": flat.count("#"), "parking": flat.count("K"), "arms": flat.count("C")}
    return {"w": w, "h": h, "rows": rows, "zones": zones, "counts": counts}


def gen_run(spec, out_path, timeout=6.0):
    """Run qnx2's generator with a time and memory limit -> (result dict, None) or (None, reason)."""
    import subprocess, tempfile, resource
    with tempfile.NamedTemporaryFile("w", suffix=".json", delete=False, dir=os.path.join(HERE, "tmp")) as fh:
        gs = dict(spec, zones=[dict(z, name=z["name"].lower()) for z in spec["zones"]])
        json.dump(gs, fh); spec_path = fh.name
    def limits():
        resource.setrlimit(resource.RLIMIT_AS, (512 << 20, 512 << 20)); resource.setrlimit(resource.RLIMIT_CPU, (10, 10))
    try:
        p = subprocess.run([sys.executable, "-I", GEN_FLOOR, "--spec", spec_path, "--out", out_path], capture_output=True,
                           text=True, timeout=timeout, preexec_fn=limits, cwd=os.path.dirname(GEN_FLOOR))
    except subprocess.TimeoutExpired:
        return None, "Layout too complex; simplify it"
    finally:
        try: os.unlink(spec_path)
        except OSError: pass
    out = (p.stdout or "").strip()
    info = {}
    try:
        info = json.loads(out.splitlines()[-1]) if out else {}
    except (ValueError, IndexError):
        info = {}
    if p.returncode != 0 or info.get("ok") is False:
        return None, (info.get("reason") or (p.stderr or out or "This layout cannot be built").strip().splitlines()[-1])[:200]
    try:
        with open(out_path) as fh:
            res = parse_map(fh.read())
    except OSError:
        return None, "the generator wrote no floor"
    if isinstance(info.get("counts"), dict):
        res["counts"].update(info["counts"])
    return res, None


def stub_fill(spec):
    """Stand-in until gen_floor.py --spec lands: shelves fill STORAGE zones like parking bays, PARKING gets pockets,
    arms line up in PICKING, a dock and problem shelf in SHIPPING. Not drivable; for the editor only."""
    w, h = spec["w"], spec["h"]
    g = [["." for _ in range(w)] for _ in range(h)]
    for x in range(w):
        g[0][x] = g[h - 1][x] = "W"
    for y in range(h):
        g[y][0] = g[y][w - 1] = "W"
    d, a = spec["rack_depth"], spec["aisle"]
    for z in spec["zones"]:
        x0, y0, x1, y1 = z["rect"]
        if z["name"] == "STORAGE":
            period = 2 * d + a if d == 2 else d + a
            for y in range(y0, y1 + 1):
                for x in range(x0, x1 + 1):
                    k = (x - x0) if spec["rack_run"] == "ns" else (y - y0)
                    if k % (d + a) < d:
                        g[y][x] = "#"
        elif z["name"] == "PARKING":
            for y in range(y0, y1 + 1):
                for x in range(x0, x1 + 1):
                    if (x - x0) % 2 == 0:
                        g[y][x] = "K"
        elif z["name"] == "PICKING":
            n = spec["arms"]; span = max(1, (x1 - x0 + 1) // max(1, n))
            for i in range(n):
                cx = min(x1 - 1, x0 + i * span + span // 2); cy = (y0 + y1) // 2
                if x0 <= cx - 1 and cx + 1 <= x1:
                    g[cy][cx - 1] = "C"; g[cy][cx] = "W"; g[cy][cx + 1] = "O"
        elif z["name"] == "SHIPPING":
            cy = (y0 + y1) // 2
            g[cy][x1] = "X"; g[max(y0, cy - 2)][x1] = "M"
    rows = ["".join(r) for r in g]
    flat = "".join(rows)
    bays, park, arms = flat.count("#"), flat.count("K"), flat.count("C")
    return {"w": w, "h": h, "rows": rows, "zones": spec["zones"], "counts": {"storage_bays": bays, "parking": park, "arms": arms,
            "max_fleet": min(park, max(4, bays // 4)) if park else max(4, bays // 4)}}


def wait_scenario_reply(since_ns, timeout):
    """The brain answers a scenario command with `brain scenario {ok, reason}`; None if it says nothing in time."""
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        with LIVE_LOCK:
            r = LIVE.scn_reply
        if r and r.get("rx", 0) >= since_ns:
            return r
        time.sleep(0.1)
    return None


def short_reason(text):
    """The brain's refusal in a few plain words for the visitor."""
    t = str(text).strip().rstrip(".")
    words = t.split()
    return (" ".join(words[:6]) if words else "The floor did not start")[:60]


def prune_user_floors(keep=50):
    try:
        files = sorted((os.path.getmtime(os.path.join(SCEN_DIR, f)), f) for f in os.listdir(SCEN_DIR) if re.match(r"^user_[a-z0-9]{6}\.map$", f))
    except OSError:
        return
    for _, f in files[:-keep] if len(files) > keep else []:
        try: os.unlink(os.path.join(SCEN_DIR, f))
        except OSError: pass

class Server(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    allow_reuse_address = True
    request_queue_size = 64

    def __init__(self, *a, **kw):
        super().__init__(*a, **kw)
        self.conn_lock = threading.Lock(); self.conns = 0; self.conns_ip = collections.Counter()

    def process_request(self, request, client_address):
        ip = client_address[0]
        with self.conn_lock:
            if self.conns >= A.max_conns or (ip not in TRUSTED and self.conns_ip[ip] >= A.max_conns_ip):   # tunnel visitors: capped per real IP in the handler
                STATS["conn_refused"] += 1
                try:
                    request.sendall(b"HTTP/1.1 503 Busy\r\nContent-Length: 0\r\nConnection: close\r\n\r\n")
                except OSError:
                    pass
                self.shutdown_request(request); return
            self.conns += 1; self.conns_ip[ip] += 1
        super().process_request(request, client_address)

    def process_request_thread(self, request, client_address):
        try:
            super().process_request_thread(request, client_address)
        finally:
            ip = client_address[0]
            with self.conn_lock:
                self.conns -= 1; self.conns_ip[ip] -= 1
                if self.conns_ip[ip] <= 0:
                    del self.conns_ip[ip]


class H(http.server.BaseHTTPRequestHandler):
    server_version = "verra-hub"; sys_version = ""
    protocol_version = "HTTP/1.1"
    timeout = 20

    def log_message(self, fmt, *a):
        pass

    # --- helpers
    def real_ip(self):
        peer = self.client_address[0]
        if peer in TRUSTED:
            v = self.headers.get("CF-Connecting-IP") or (self.headers.get("X-Forwarded-For") or "").split(",")[0].strip()
            if v:
                return v[:64], False
            return "proxy-unknown", False                # security review Dec 14: through the tunnel without a visitor header = outsider
        return peer, peer in ("127.0.0.1", "::1") or (bool(os.environ.get("VERRA_TRUSTED_PREFIX")) and peer.startswith(os.environ.get("VERRA_TRUSTED_PREFIX")))

    def host_ok(self):
        h = (self.headers.get("Host") or "").lower()
        h = h.rsplit(":", 1)[0] if not h.startswith("[") else h
        return h in HOSTS

    def origin_ok(self):
        o = (self.headers.get("Origin") or "").lower()
        if not o:
            return False
        if o in EXTRA_ORIGINS:
            return True
        u = urlsplit(o)
        return u.scheme in ("http", "https") and (u.hostname or "") in HOSTS and o == "%s://%s" % (u.scheme, (self.headers.get("Host") or "").lower())

    def send(self, code, body, ctype="application/json; charset=utf-8", extra=None, cache="no-store"):
        if isinstance(body, str):
            body = body.encode()
        self.send_response(code)
        for k, v in (("Content-Type", ctype), ("Content-Length", str(len(body))), ("Cache-Control", cache),
                     ("X-Content-Type-Options", "nosniff"), ("Content-Security-Policy", CSP),
                     ("Referrer-Policy", "no-referrer"), ("X-Robots-Tag", "noindex, nofollow")):
            self.send_header(k, v)
        for k, v in (extra or {}).items():
            self.send_header(k, v)
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def gate_fwd(self, path, body):
        """qnx2 Dec 14: the gate's three routes, passed through unchanged; the visitor is named by the hub's own real_ip()"""
        ip, _ = self.real_ip()
        req = urllib.request.Request("http://%s%s" % (A.gate, path), data=body, method="POST" if body is not None else "GET",
                                     headers={"Content-Type": "application/json", "X-Verra-Visitor": ip})
        try:
            with urllib.request.urlopen(req, timeout=5) as r:
                code, out = r.status, r.read(65536)
        except urllib.error.HTTPError as e:
            code, out = e.code, e.read(65536)
        except Exception:
            return self.jerr(503, "gate unavailable")
        return self.send(code, out)

    def jerr(self, code, msg):
        self.send(code, json.dumps({"ok": False, "err": msg}))

    def route(self):
        u = urlsplit(self.path)
        path = u.path
        if path.startswith("/verra/live"):
            path = path[len("/verra/live"):] or "/"
        return path, parse_qs(u.query, max_num_fields=8)

    # --- GET
    def do_HEAD(self):
        self.do_GET()

    def do_GET(self):
        if not self.host_ok():
            return self.jerr(421, "unknown host")
        path, qs = self.route()
        STATS["http_get"] += 1
        if A.gate and path == "/api/gate/status":
            return self.gate_fwd(path, None)
        if path in ("/", "/index.html"):
            return self.site("index.html")
        if path.startswith("/") and (path[1:] in SITE_FILES or SITE_EXTRA.match(path[1:])):
            return self.site(path[1:])
        if path == "/api/stream":
            return self.stream_live()
        if path == "/api/replay":
            return self.stream_replay(qs)
        if path == "/api/runs":                       # organisers' rule (Dec 13): runs on another OS and the QNX-vs-other stress runs stay off the public list
            rs = list_runs()
            if not self.real_ip()[1]:
                rs = [r for r in rs if not re.search(r"stress|linux", r.get("run", ""), re.I) and r.get("target") != "linux" and "linux" not in (r.get("targets") or [])]
            return self.send(200, json.dumps({"live": RUN.id, "runs": rs}))
        if path == "/api/loadproof":
            return self.loadproof(qs)
        if path == "/api/src":
            return self.src(qs)
        if path == "/api/skill":
            return self.skill(qs)
        if path == "/api/frame":
            return self.frame(qs)
        if path == "/api/unitlog":
            return self.unitlog(qs)
        if path == "/api/stress":                     # internal only (organisers' rule): it compares platforms
            if not self.real_ip()[1]:
                return self.jerr(404, "not here")
            return self.stress()
        if path == "/api/selfimprove":
            try:
                with open(os.path.join(VERRA, "agent", "selfimprove", "curve.json"), "rb") as fh:
                    body = fh.read(4 << 20)
                json.loads(body)
            except (OSError, ValueError):
                return self.jerr(404, "no self-improvement results yet")
            return self.send(200, body)
        if path == "/api/status":
            with LIVE_LOCK:
                age = (time.monotonic_ns() - LIVE.rx) / 1e9 if LIVE.rx else None
            return self.send(200, json.dumps({"run": RUN.id, "lines": RUN.lines, "telemetry_age_s": age,
                                              "out_mbit": round(OUT["rate"] * 8 / 1e6, 2),
                                              "viewers": len(CLIENTS.live), "replays": CLIENTS.replays,
                                              "stats": dict(STATS), "hub": VERSION}))
        return self.jerr(404, "not found")

    def site(self, name):
        p = os.path.realpath(os.path.join(A.site, name))
        if not p.startswith(os.path.realpath(A.site) + os.sep) or not os.path.isfile(p):
            return self.jerr(404, "not found")
        ctype = SITE_FILES.get(name) or EXT_TYPES[os.path.splitext(name)[1]]
        cache = "public, max-age=86400, immutable" if name.startswith("vendor/") else "no-cache"
        if name.endswith(".woff2"):                      # already compressed
            with open(p, "rb") as f:
                return self.send(200, f.read(), ctype, cache=cache)
        mt = os.path.getmtime(p)
        if "gzip" in (self.headers.get("Accept-Encoding") or "") and not name.endswith(".svg"):
            hit = GZ_CACHE.get(p)
            if not hit or hit[0] != mt:
                with open(p, "rb") as f:
                    hit = GZ_CACHE[p] = (mt, __import__("gzip").compress(f.read(), 6))
            return self.send(200, hit[1], ctype, cache=cache, extra={"Content-Encoding": "gzip", "Vary": "Accept-Encoding"})
        with open(p, "rb") as f:
            return self.send(200, f.read(), ctype, cache=cache)

    def floor(self, run):
        ip, local = self.real_ip()
        if not self.origin_ok() and not (local and not self.headers.get("Origin")):
            return self.jerr(403, "origin not allowed")
        if not PREVIEW_BUCKET.take(ip):
            return self.jerr(429, "slow down")
        try:
            n = int(self.headers.get("Content-Length") or "-1")
            body = json.loads(self.rfile.read(n)) if 0 < n <= 8192 else None
        except ValueError:
            body = None
        spec, why = floor_spec(body)
        if why:
            return self.send(200, json.dumps({"ok": False, "reason": why}))
        os.makedirs(os.path.join(HERE, "tmp"), exist_ok=True)
        real = gen_has_spec()
        if not run:
            if real:
                res, why = gen_run(spec, os.path.join(HERE, "tmp", "preview_%d.map" % threading.get_ident()), timeout=4.0)
                if why:
                    return self.send(200, json.dumps({"ok": False, "reason": why, "engine": "gen_floor"}))
            else:
                res = stub_fill(spec)
            return self.send(200, json.dumps(dict(res, ok=True, engine="gen_floor" if real else "stub")))
        # run: write brain/scenarios/user_<id>.map with qnx2's generator, then the scenario command (visitor cooldown)
        if not real:
            return self.send(200, json.dumps({"ok": False, "reason": "Floor builder unavailable; try later"}))
        with LIVE_LOCK:
            n_arms = len((LIVE.map or {}).get("cells") or []) or spec["arms"]
        spec = dict(spec, arms=n_arms)                   # the arms that are running (the launcher keeps their count)
        operator = local and body.get("by") == "operator"
        if not operator and time.monotonic() - SCN["last"] < A.scenario_cooldown_s:
            return self.send(200, json.dumps({"ok": False, "reason": "the floor was just changed; next change in %d s" % math.ceil(A.scenario_cooldown_s - (time.monotonic() - SCN["last"]))}))
        name = "user_" + secrets.token_hex(3)
        res, why = gen_run(spec, os.path.join(SCEN_DIR, name + ".map"), timeout=8.0)
        if why:
            return self.send(200, json.dumps({"ok": False, "reason": why}))
        prune_user_floors()
        if not operator:
            SCN["last"] = time.monotonic()
        who = "operator" if operator else "visitor:" + hashlib.sha256(SALT + ip.encode()).hexdigest()[:10]
        sent = {"cmd": "scenario", "name": name, "robots": spec["robots"], "seed": int(time.time()) % 100000,
                "specs": {"cells": spec["arms"]}, "by": "operator" if operator else "human"}
        time.sleep(2.0)                                  # the new .map reaches the QNX guest (mapsync) in about a second
        t_sent = time.monotonic_ns(); start_scenario(sent, who)
        reply = wait_scenario_reply(t_sent, 3.0)
        if reply is not None and reply.get("ok") is False:
            time.sleep(2.0); t_sent = time.monotonic_ns(); forward(sent, who)
            reply = wait_scenario_reply(t_sent, 3.0)
            if reply is not None and reply.get("ok") is False:
                return self.send(200, json.dumps({"ok": False, "reason": short_reason(reply.get("reason") or reply.get("why") or "")}))
        return self.send(200, json.dumps({"ok": True, "name": name, "counts": res.get("counts")}))

    def focus(self):
        """v1.8: a viewer focuses a robot or a cell (or nothing). Drives the brain's watch, at most 4 at once."""
        ip, _ = self.real_ip()
        if not self.origin_ok() or not FOCUS_BUCKET.take(ip):
            return self.jerr(429, "slow down")
        try:
            n = int(self.headers.get("Content-Length") or "-1")
            body = json.loads(self.rfile.read(n)) if 0 < n <= 300 else None
        except ValueError:
            body = None
        if not isinstance(body, dict):
            return self.jerr(400, "bad")
        c = CLIENTS.by_cid(str(body.get("cid", ""))[:32])
        if not c:
            return self.jerr(404, "no such viewer")
        r, cl = body.get("robot"), body.get("cell")
        if isint(r) and 0 <= r < 4096: key = "r%d" % r
        elif isint(cl) and 0 <= cl < 16: key = "c%d" % cl
        else: key = None
        c.focus = key; c.focus_t = time.monotonic(); c.watch_sent = None; c.focus_sent = None
        return self.send(200, json.dumps({"ok": True, "focus": key}))

    def src(self, qs):
        """v1.8: the real source of the process in focus, read-only, from an allowlist."""
        f = (qs.get("f") or [""])[0]
        if SKILL_RE.match(f[7:] if f.startswith("skills/") else ""):
            base = os.path.realpath(A.skills); p = os.path.realpath(os.path.join(base, f[7:]))
        elif SRC_RE.match(f) and f not in SRC_DENY:
            base = os.path.realpath(VERRA); p = os.path.realpath(os.path.join(base, f))
        else:
            return self.jerr(400, "not an allowed source file")
        if not p.startswith(base + os.sep) or not os.path.isfile(p):
            return self.jerr(404, "no such file")
        if os.path.getsize(p) > 262144:
            return self.jerr(413, "file too big")
        with open(p, "rb") as fh:
            data = fh.read()
        return self.send(200, data, "text/plain; charset=utf-8", cache="no-cache",
                         extra={"X-Src-Sha256": hashlib.sha256(data).hexdigest()})

    def client_stat(self):
        """Once per page: the 3D view's renderer string and an fps bucket, so the first real visitors tell us the
        hardware frame rate. No IP, no time finer than the minute; written to hub/logs/client_gpu.jsonl."""
        ip, _ = self.real_ip()
        if not self.origin_ok() or not CLIENT_STAT_BUCKET.take(ip):
            return self.jerr(429, "no")
        try:
            n = int(self.headers.get("Content-Length") or "-1")
            body = json.loads(self.rfile.read(n)) if 0 < n <= 900 else None
        except ValueError:
            body = None
        if not isinstance(body, dict):
            return self.jerr(400, "bad")
        fps = body.get("fps")
        bucket = None if not num(fps) else next(b for b in ("<10", "10-20", "20-30", "30-45", "45-60", "60+")
                                                if fps < {"<10": 10, "10-20": 20, "20-30": 30, "30-45": 45, "45-60": 60, "60+": 1e9}[b])
        rec = {"utc_min": time.strftime("%Y-%m-%dT%H:%MZ", time.gmtime()), "renderer": str(body.get("renderer", ""))[:120],
               "fps": bucket, "robots": body.get("robots") if isint(body.get("robots")) else None,
               "mobile": bool(body.get("mobile")), "view": str(body.get("view", ""))[:8]}
        for k in ("ft_n", "ft_p50", "ft_p95", "ft_p99", "ft_max", "ft_over33", "long_n", "long_ms"):   # frame times over 30 s (ms), long tasks
            v = body.get(k)
            if num(v) and 0 <= v < 1e7:
                rec[k] = round(float(v), 1)
        os.makedirs(os.path.join(HERE, "logs"), exist_ok=True)
        with CLIENT_STAT_LOCK, open(os.path.join(HERE, "logs", "client_gpu.jsonl"), "a") as fh:
            fh.write(json.dumps(rec) + "\n")
        return self.send(204, b"")

    def skill(self, qs):
        """v1.6: a deployed skill's source, read-only, by checked name; sha256 in a header so the page can compare."""
        name = (qs.get("name") or [""])[0]
        if not SKILL_RE.match(name):
            return self.jerr(400, "bad skill name")
        base = os.path.realpath(A.skills)
        p = os.path.realpath(os.path.join(base, name))
        if not p.startswith(base + os.sep) or not os.path.isfile(p):
            return self.jerr(404, "no such skill file")
        if os.path.getsize(p) > 65536:
            return self.jerr(413, "skill file too big")
        with open(p, "rb") as fh:
            data = fh.read()
        return self.send(200, data, "text/plain; charset=utf-8", cache="no-cache",
                         extra={"X-Skill-Sha256": hashlib.sha256(data).hexdigest()})

    def loadproof(self, qs):
        """Under-load proof (hub/loadproof.py): our software on QNX under background load, one recording, no second platform."""
        ip, _ = self.real_ip()
        if not FOCUS_BUCKET.take(ip):
            return self.jerr(429, "slow down")
        run = (qs.get("run") or [""])[0]
        if not run:
            cands = [n for n in sorted(os.listdir(A.runs), reverse=True) if re.search(r"-stress\d+_qnx$", n)]
            run = cands[0] if cands else ""
        if not RUN_RE.match(run):
            return self.jerr(404, "no under-load recording")
        try:
            sys.path.insert(0, HERE) if HERE not in sys.path else None
            import loadproof
            d = loadproof.build(os.path.join(A.runs, run))
        except Exception as e:
            return self.jerr(500, "unreadable: " + type(e).__name__)
        return self.send(200, json.dumps(d)) if d else self.jerr(404, "no under-load recording")

    def stress(self):
        """Stress-test results (hub/stress.py): qnx2's combined JSON, else built from the raw repeat files."""
        ip, _ = self.real_ip()
        if not FOCUS_BUCKET.take(ip):
            return self.jerr(429, "slow down")
        try:
            sys.path.insert(0, HERE) if HERE not in sys.path else None
            import stress
            d = stress.build(os.path.join(VERRA, "brain", "bench", "ramp"))
        except Exception as e:                              # a bad results file must not take the hub down
            return self.jerr(500, "stress results unreadable: " + type(e).__name__)
        if not d:
            return self.jerr(404, "no stress results yet")
        body = json.dumps(d, separators=(",", ":")).encode()
        if "gzip" in (self.headers.get("Accept-Encoding") or ""):
            return self.send(200, __import__("gzip").compress(body, 6), extra={"Content-Encoding": "gzip", "Vary": "Accept-Encoding"})
        return self.send(200, body)

    def unitlog(self, qs):
        """One robot's or cell's plain-word log for a whole run (its trace "why" lines), up to rx=upto when given."""
        rid = (qs.get("run") or [""])[0]; u = (qs.get("u") or [""])[0]
        if rid in ("", "current"):
            rid = RUN.id or ""
        if not RUN_RE.match(rid) or not re.match(r"^[rc][0-9]{1,4}$", u) or not os.path.isfile(os.path.join(A.runs, rid, "telemetry.jsonl")):
            return self.jerr(400, "bad run or unit")
        ip, local = self.real_ip()
        if not FOCUS_BUCKET.take(ip):
            return self.jerr(429, "slow down")
        why = run_open_err(rid, local)
        if why:
            return self.jerr(503 if why.startswith("busy") else 404, why)
        try:
            upto = int((qs.get("upto") or ["0"])[0])
        except ValueError:
            upto = 0
        ix = get_index(rid)
        with ix.lock:
            lst = list(ix.ulog.get(u, []))
        if upto > 0:
            lst = [x for x in lst if x[0] <= upto]
        body = json.dumps({"run": rid, "u": u, "t0": ix.t0, "lines": lst[-3000:]}, separators=(",", ":")).encode()
        if "gzip" in (self.headers.get("Accept-Encoding") or "") and len(body) > 1024:
            return self.send(200, __import__("gzip").compress(body, 6), extra={"Content-Encoding": "gzip", "Vary": "Accept-Encoding"})
        return self.send(200, body)

    def frame(self, qs):
        rid = (qs.get("run") or [""])[0]; f = (qs.get("f") or [""])[0]
        if rid in ("", "current"):
            rid = RUN.id or ""
        if not RUN_RE.match(rid) or not FRAME_RE.match(f):
            return self.jerr(400, "bad run or frame name")
        if not self.real_ip()[1] and rid != RUN.id and rid not in public_run_ids():
            return self.jerr(404, "no such frame")
        base = os.path.realpath(os.path.join(A.runs, rid))
        p = os.path.realpath(os.path.join(base, f))
        if not p.startswith(base + os.sep + "frames" + os.sep) or not os.path.isfile(p):
            return self.jerr(404, "no such frame")
        if os.path.getsize(p) > MAX_FRAME_BYTES:
            return self.jerr(413, "frame too big")
        with open(p, "rb") as fh:
            return self.send(200, fh.read(), "application/octet-stream", cache="private, max-age=3600")

    def sse_head(self):
        self.gz = zlib.compressobj(5, zlib.DEFLATED, 31) if "gzip" in (self.headers.get("Accept-Encoding") or "") else None
        self.send_response(200)
        for k, v in (("Content-Type", "text/event-stream"), ("Cache-Control", "no-store, no-transform"), ("X-Accel-Buffering", "no"),
                     ("X-Content-Type-Options", "nosniff"), ("Connection", "keep-alive")):
            self.send_header(k, v)
        if self.gz:
            self.send_header("Content-Encoding", "gzip"); self.send_header("Vary", "Accept-Encoding")
        self.end_headers()
        self.close_connection = True

    def out(self, data):
        if self.gz:
            data = self.gz.compress(data)
        if data:
            self.wfile.write(data); count_out(len(data))

    def oflush(self):
        if self.gz:
            data = self.gz.flush(zlib.Z_SYNC_FLUSH)
            self.wfile.write(data); count_out(len(data))
        self.wfile.flush()

    def out_budget_full(self):
        return OUT["rate"] * 8 / 1e6 > A.max_out_mbit * 0.85

    def stream_live(self):
        ip, _ = self.real_ip()
        c = Client(ip)
        err = CLIENTS.add(c)
        if err:
            return self.jerr(503, err)
        STATS["sse_opened"] += 1
        try:
            self.sse_head()
            if self.out_budget_full() and len(CLIENTS.live) > 1:
                STATS["sse_full"] += 1
                self.out(b"retry: 60000\n\n" + sse("full", {"run": RUN.id, "viewers": len(CLIENTS.live) - 1,
                                                              "out_mbit": round(OUT["rate"] * 8 / 1e6, 1)}))
                self.oflush(); return
            with LIVE_LOCK:
                snap = LIVE.snapshot()
            snap["now"] = time.monotonic_ns(); snap["run"] = RUN.id; snap["mode"] = "live"; snap["cid"] = c.cid
            with LIVE_LOCK:
                snap["stats"] = LIVE.stats.out()
            self.out(b"retry: 3000\n\n" + sse("snap", snap)); self.oflush()
            while not c.dead:
                try:
                    data = c.q.get(timeout=15)
                except queue.Empty:
                    data = b": ping\n\n"
                self.out(data)
                # drain what queued up while writing, in one go
                while True:
                    try:
                        self.out(c.q.get_nowait())
                    except queue.Empty:
                        break
                self.oflush()
        except (OSError, ValueError):
            pass
        finally:
            CLIENTS.remove(c)

    def stream_replay(self, qs):
        rid = (qs.get("run") or [""])[0]
        try:
            t = float((qs.get("t") or ["0"])[0]); speed = float((qs.get("speed") or ["1"])[0])
        except ValueError:
            return self.jerr(400, "bad t or speed")
        if not math.isfinite(t) or not math.isfinite(speed):
            return self.jerr(400, "bad t or speed")
        speed = min(32.0, max(0.25, speed))
        if not RUN_RE.match(rid) or not os.path.isfile(os.path.join(A.runs, rid, "telemetry.jsonl")):
            return self.jerr(404, "no such run")
        ip, local = self.real_ip()
        why = run_open_err(rid, local)
        if why:
            return self.jerr(503 if why.startswith("busy") else 404, why)
        c = Client(ip)
        err = CLIENTS.add(c, replay=True)
        if err:
            return self.jerr(503, err)
        STATS["replay_opened"] += 1
        try:
            ix = get_index(rid)
            if ix.t0 is None:
                return self.jerr(404, "empty run")
            if t < 0:                                   # negative t: that many seconds before the end
                t = max(0.0, (ix.t1 - ix.t0) / 1e9 + t)
            target = min(ix.t0 + int(t * 1e9), max(ix.t0, ix.t1 - 2_000_000_000))   # past the end: the last 2 s
            key = ix.seek(target)
            fl = Floor(); fl.load(json.loads(zlib.decompress(key[2]))); fl.stats = pickle.loads(zlib.decompress(key[3]))
            self.sse_head()
            if OUT["rate"] * 8 / 1e6 > A.max_out_mbit:
                STATS["replay_full"] += 1
                self.out(b"retry: 60000\n\n" + sse("full", {"run": rid, "replay": True})); self.oflush(); return
            info = {"run": rid, "t0": ix.t0, "t1": ix.t1, "dur_s": (ix.t1 - ix.t0) / 1e9, "speed": speed}
            self.out(b"retry: 3000\n\n" + sse("info", info)); self._rtick = 0
            with open(ix.path, "rb") as f:
                f.seek(key[1])
                # fast-forward to the target without emitting
                pending = None
                for line in f:
                    try:
                        m = json.loads(line)
                    except ValueError:
                        continue
                    if not isint(m.get("rx")):
                        continue
                    if m["rx"] >= target:
                        pending = m; break
                    fl.apply(m)
                fl.clear_dirty()
                snap = fl.snapshot(); snap["now"] = target; snap["run"] = rid; snap["mode"] = "replay"
                snap["routes"] = {str(kk): vv for kk, vv in fl.routes.items()}; snap["traces"] = fl.traces
                snap["t_s"] = (target - ix.t0) / 1e9
                self.out(sse("snap", snap)); self.oflush()
                wall0 = time.monotonic(); rx0 = target; next_emit = wall0 + 0.1
                lines = iter(f)
                done = pending is None
                while not done:
                    m = pending
                    due = wall0 + (m["rx"] - rx0) / 1e9 / speed
                    now = time.monotonic()
                    while now < due:
                        if now >= next_emit:
                            self.emit_replay(fl, rx0 + int((now - wall0) * speed * 1e9), ix); next_emit += 0.1
                        time.sleep(max(0.0, min(due, next_emit) - now)); now = time.monotonic()
                    fl.apply(m)
                    pending = None
                    for line in lines:
                        try:
                            mm = json.loads(line)
                        except ValueError:
                            continue
                        if isint(mm.get("rx")):
                            pending = mm; break
                    if pending is None:
                        done = True
                    if time.monotonic() >= next_emit:
                        self.emit_replay(fl, rx0 + int((time.monotonic() - wall0) * speed * 1e9), ix); next_emit += 0.1
                self.emit_replay(fl, fl.rx, ix)
                self.out(sse("end", {"run": rid})); self.oflush()
        except (OSError, ValueError):
            pass
        finally:
            CLIENTS.remove(c, replay=True)

    def emit_replay(self, fl, now_rx, ix):
        self._rtick += 1
        b = fl.take_batch(robots=(self._rtick % max(1, round(10 / max(0.5, A.robot_hz))) == 0), focus_data=True)
        b["now"] = now_rx; b["t_s"] = (now_rx - ix.t0) / 1e9
        self.out(sse("b", b))
        if self._rtick % 20 == 1:
            self.out(sse("stats", fl.stats.out(heat=(self._rtick % 100 == 1))))
        self.oflush()

    # --- POST
    def do_POST(self):
        if not self.host_ok():
            return self.jerr(421, "unknown host")
        path, _ = self.route()
        if A.gate and path in ("/api/gate/fix", "/api/gate/kill"):
            ip, local = self.real_ip()
            if not self.origin_ok() and not (local and not self.headers.get("Origin")):
                return self.jerr(403, "origin not allowed")
            if self.headers.get("Transfer-Encoding"):
                return self.jerr(411, "length required")
            try:
                n = int(self.headers.get("Content-Length") or "0")
            except ValueError:
                n = -1
            if n < 0 or n > 64:
                return self.jerr(413, "body too large")
            return self.gate_fwd(path, self.rfile.read(n) if n else b"")
        if path == "/api/focus":
            return self.focus()
        if path in ("/api/floor/preview", "/api/floor/run"):
            if A.visitor_cmds and "scenario" not in A.visitor_cmds.split(",") and not self.real_ip()[1]:
                return self.jerr(403, "not open to visitors on this floor")   # security review Dec 14
            return self.floor(path.endswith("run"))
        if path == "/api/client_stat":
            return self.client_stat()
        if path != "/api/cmd":
            return self.jerr(404, "not found")
        ip, local = self.real_ip()
        scripted = False
        if not self.origin_ok():
            # the scripted operator (qnx3) posts from this machine without an Origin header
            if not (local and not self.headers.get("Origin")):
                STATS["cmd_bad_origin"] += 1
                return self.jerr(403, "origin not allowed")
            scripted = True
        if self.headers.get("Transfer-Encoding"):
            return self.jerr(411, "length required")
        try:
            n = int(self.headers.get("Content-Length") or "-1")
        except ValueError:
            n = -1
        if not 0 < n <= 2048:
            return self.jerr(413, "body 1..2048 bytes")
        try:
            body = json.loads(self.rfile.read(n))
        except ValueError:
            return self.jerr(400, "bad json")
        if not isinstance(body, dict):
            return self.jerr(400, "bad json")
        by_req = body.get("by")
        if scripted:
            if by_req not in ("scripted", "operator"):
                return self.jerr(400, 'local tools must send "by":"scripted" or "operator"')
            by = by_req
        else:
            by = "human"
        operator = local and (scripted or by_req == "operator")
        sent, err = validate(body, operator)
        if not err and A.visitor_cmds and not operator and sent["cmd"] not in A.visitor_cmds.split(","):
            err = (403, "not open to visitors on this floor")
        if err:
            STATS["cmd_rejected"] += 1
            return self.jerr(*err)
        c = sent["cmd"]
        if c == "scenario" and not operator and time.monotonic() - SCN["last"] < A.scenario_cooldown_s:
            left = A.scenario_cooldown_s - (time.monotonic() - SCN["last"])
            return self.jerr(429, "the floor was just changed; next change in %d s" % math.ceil(left))
        per_ip, glob = LIMITS[c]
        if not scripted and not per_ip.take(ip):
            STATS["cmd_rate_ip"] += 1
            return self.jerr(429, "slow down: %s is rate limited per visitor" % c)
        if not glob.take("g") and not scripted:
            STATS["cmd_rate_global"] += 1
            return self.jerr(429, "busy: others just did that, try in a few seconds")
        if c == "scenario" and not operator:
            SCN["last"] = time.monotonic()
        if c == "help_answer":
            ANSWERED[sent["req"]] = by
            while len(ANSWERED) > 256:
                ANSWERED.popitem(last=False)
        if c == "person":
            PERSON["on_by_visitor"] = time.monotonic() if (sent["on"] and by == "human") else 0.0
        sent["by"] = by
        who = by if by != "human" else "visitor:" + hashlib.sha256(SALT + ip.encode()).hexdigest()[:10]
        if c == "scenario":
            ferr = start_scenario(sent, who)
        else:
            ferr = forward(sent, who)
        if ferr:
            return self.jerr(502, "brain unreachable")
        return self.send(200, json.dumps({"ok": True, "sent": sent}))


def main():
    for addr in [x.strip() for x in A.udp_bind.split(",") if x.strip()]:   # e.g. 127.0.0.1,127.0.0.1
        threading.Thread(target=udp_loop, args=(addr,), daemon=True).start()
    threading.Thread(target=broadcaster, daemon=True).start()
    srv = Server((A.bind, A.http_port), H)
    log("http on %s:%d  cmd -> %s:%d  site %s" % (A.bind, A.http_port, CMD_ADDR[0], CMD_ADDR[1], A.site))
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        RUN.flush(); RUN.write_meta()


if __name__ == "__main__":
    main()
