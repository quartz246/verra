#!/usr/bin/env python3
"""split_run.py RUN T0 T1 [--out DIR] - cut a time window out of a long recording (an 8-hour shift is several GB, too big
for the capture page to load) into its own run folder that replays complete from its first second.

T0, T1: seconds of run time (from the run's first line). The slice is written to hub/slices/<RUN>_s<T0>_<T1>/ (the capture
server serves runs from there too): telemetry.jsonl = a state preamble + every line with T0 <= t <= T1, meta.json, and a
link to the run's camera frames.

The preamble re-states, as of T0, everything a page needs that is not re-sent continuously: the floor map (every part of the
last map), skus, the last world bin of every tote (all its parts), every tote's last row, every robot's last row, each cell's
last joints / vision / tool / loop line, the brain's last metric / procs / ipc, the agents' cases still open at T0 (all their
stage lines and the last 40 say lines), deployed skills, the last reset, and the last world preloaded. Preamble lines keep
their content and get rx (and t) just before T0, in their original order, so a replay of the slice starts with a complete
floor. Nothing is invented: every preamble line is a line of the run.

Memory: one pass, state kept per key (last line only), so an 8-hour file needs a few hundred MB at most."""
import argparse, json, os, re, sys

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
VERRA = os.path.dirname(HERE)
RUN_RE = re.compile(r"^[0-9]{8}-[0-9]{6}(-[A-Za-z0-9_]{1,32})?$")

ap = argparse.ArgumentParser()
ap.add_argument("run"); ap.add_argument("t0", type=float); ap.add_argument("t1", type=float)
ap.add_argument("--runs", default=os.path.join(VERRA, "runs"))
ap.add_argument("--out", default=os.path.join(HERE, "slices"))
A = ap.parse_args()
if not RUN_RE.match(A.run) or A.t1 <= A.t0 or A.t0 < 0:
    sys.exit("usage: split_run.py RUN T0 T1 (seconds, T0 < T1)")
src = os.path.join(A.runs, A.run)
tag = A.run.split("-", 2)[2] if A.run.count("-") >= 2 else "run"
name = "%s-%s_s%d_%d" % ("-".join(A.run.split("-")[:2]), tag[:14], int(A.t0), int(A.t1))
if not RUN_RE.match(name):
    sys.exit("slice name not valid: " + name)
dst = os.path.join(A.out, name)
os.makedirs(dst, exist_ok=True)

state = {}            # key -> (order, raw line)
order = [0]
open_cases = {}       # case -> [raw lines] (stage lines; say lines capped)
closed = set()


def keep(key, raw):
    order[0] += 1
    state[key] = (order[0], raw)


def key_of(m):
    k, src_ = m.get("k"), m.get("src")
    if k == "map":
        return ("map", m.get("part", 0))
    if k in ("skus", "metric", "procs", "ipc", "preloaded", "reset", "scenario", "agentstate"):
        return (k, src_, m.get("part") if k == "procs" else None)
    if k == "bin" and m.get("tote") is not None:
        return ("bin", m["tote"], m.get("part", 0))
    if k in ("joints", "vision", "tool", "loop") and m.get("cell") is not None:
        return (k, m["cell"])
    if k == "deploy" or (k == "skill" and m.get("ev") in ("deploy", "rollback")):
        return ("skill", m.get("kind") or m.get("skill") or m.get("name"))
    return None


tote_rows, robot_rows, bin_keys = {}, {}, {}
first = None
first_start = None
restock_pending = False
SH_KEYS = ("lines_done", "orders_done", "orders_shipped", "exceptions", "lines_manual")
sh_base = dict.fromkeys(SH_KEYS, 0); sh_last = None; sh_restocks = []
pre_t = None
n_in = n_pre = 0
p_src = os.path.join(src, "telemetry.jsonl")
out_body = open(os.path.join(dst, "telemetry.body.tmp"), "w")
with open(p_src, "rb") as fh:
    for raw in fh:
        if not raw.endswith(b"\n"):
            break
        try:
            m = json.loads(raw)
        except ValueError:
            continue
        rx = m.get("rx")
        if not isinstance(rx, int):
            continue
        if first is None:
            first = rx
        t = (rx - first) / 1e9
        if t > A.t1:
            break
        if t >= A.t0:
            if pre_t is None:
                pre_t = rx
            out_body.write(raw.decode("utf-8", "replace")); n_in += 1
            continue
        k = m.get("k")
        if k == "reset" and m.get("src") == "brain" and m.get("by") == "restock":
            restock_pending = True
            if m.get("phase") == "returning":
                sh_restocks.append({"rx": rx, "epoch": m.get("epoch"), "end": None})
        if k == "reset" and m.get("src") == "brain" and m.get("by") != "restock" and m.get("phase") == "done":
            sh_base = dict.fromkeys(SH_KEYS, 0); sh_last = None; sh_restocks = []
        if k == "order" and m.get("src") == "brain" and m.get("ev") == "new" and sh_restocks and sh_restocks[-1]["end"] is None:
            sh_restocks[-1]["end"] = rx
        if k == "metric" and m.get("src") == "brain":    # shift totals across brain epochs (a restock restarts the counters)
            if sh_last and m.get("lines_done") is not None and sh_last.get("lines_done") is not None and m["lines_done"] + 3 < sh_last["lines_done"]:
                for kk in SH_KEYS:
                    if sh_last.get(kk) is not None:
                        sh_base[kk] += sh_last[kk]
            sh_last = {kk: m.get(kk) for kk in SH_KEYS}
        if k == "start" and m.get("src") == "brain":     # the shift's start: the latest brain start that does not follow a restock
            if not restock_pending:
                first_start = raw                        # kept with its real time (orig_rx) for the shift clock
                sh_base = dict.fromkeys(SH_KEYS, 0); sh_last = None; sh_restocks = []
            restock_pending = False
        if k == "bin" and m.get("tote") is not None:
            if m.get("part", 0) == 0:                    # a new emission of a tote: drop its old parts
                for kk in bin_keys.pop(m["tote"], ()):
                    state.pop(kk, None)
            bin_keys.setdefault(m["tote"], set()).add(("bin", m["tote"], m.get("part", 0)))
        if k == "map" and m.get("part", 0) == 0:
            for kk in [kk for kk in state if kk[0] == "map"]:
                del state[kk]
        kk = key_of(m)
        if kk:
            keep(kk, raw); continue
        if k == "totes":
            for r in m.get("totes", m.get("t")) or []:
                if isinstance(r, list) and r:
                    tote_rows[r[0]] = r
            continue
        if k == "robots" and isinstance(m.get("r"), list):
            for r in m["r"]:
                if isinstance(r, list) and r:
                    robot_rows[r[0]] = r
            continue
        if m.get("src") == "agent" and m.get("case") is not None:
            c = m["case"]
            if k == "case" and m.get("stage") in ("closed", "failed"):
                closed.add(c); open_cases.pop(c, None); continue
            if c in closed:
                continue
            lst = open_cases.setdefault(c, [])
            if k == "say":
                lst.append(raw)
                says = [x for x in lst if b'"k":"say"' in x]
                if len(says) > 40:
                    lst.remove(says[0])
            else:
                lst.append(raw)
out_body.close()
if first is None or pre_t is None:
    os.unlink(os.path.join(dst, "telemetry.body.tmp"))
    sys.exit("no lines in that window")

# preamble: every kept line, then the synthesized tote / robot rows, all just before T0 (1 us apart, original order)
pre = [raw for _, raw in sorted(state.values())]
for c, lst in open_cases.items():
    pre.extend(lst)
base = pre_t - (len(pre) + 1 + (len(tote_rows) + 199) // 200 + (len(robot_rows) + 19) // 20 + 4) * 1000
with open(os.path.join(dst, "telemetry.jsonl"), "w") as out:
    i = 0
    if first_start is not None:
        m = json.loads(first_start); m["orig_rx"] = m["rx"]; pre.insert(0, json.dumps(m).encode())
    for raw in pre:
        m = json.loads(raw)
        if m.get("src") in ("agent", "cell", "world") and isinstance(m.get("rx"), int) and "orig_rx" not in m:
            m["orig_rx"] = m["rx"]                       # agents' case lines and the cells' camera tries keep their real time
        m["rx"] = base + i * 1000; m["preamble"] = 1; i += 1
        out.write(json.dumps(m, separators=(",", ":")) + "\n"); n_pre += 1
    rows = list(tote_rows.values())
    for p in range(0, len(rows), 200):
        out.write(json.dumps({"src": "brain", "k": "totes", "full": True, "part": p // 200, "parts": (len(rows) + 199) // 200,
                              "totes": rows[p:p + 200], "rx": base + i * 1000, "preamble": 1}, separators=(",", ":")) + "\n"); i += 1; n_pre += 1
    out.write(json.dumps({"src": "page", "k": "shift_base", "base": sh_base, "last": sh_last, "restocks": sh_restocks, "rx": base + i * 1000, "preamble": 1,
                          "note": "shift totals of earlier brain epochs, summed by split_run from the run's own brain metric lines"}, separators=(",", ":")) + "\n"); i += 1; n_pre += 1
    rr = list(robot_rows.values())
    for p in range(0, len(rr), 20):
        out.write(json.dumps({"src": "brain", "k": "robots", "r": rr[p:p + 20], "rx": base + i * 1000, "preamble": 1}, separators=(",", ":")) + "\n"); i += 1; n_pre += 1
    with open(os.path.join(dst, "telemetry.body.tmp")) as body:
        for line in body:
            out.write(line)
os.unlink(os.path.join(dst, "telemetry.body.tmp"))
meta = {}
try:
    with open(os.path.join(src, "meta.json")) as fh:
        meta = json.load(fh)
except (OSError, ValueError):
    pass
meta.update({"run_id": name, "slice_of": A.run, "from_s": A.t0, "to_s": A.t1, "preamble_lines": n_pre, "lines": n_in,
             "note": "a time window of " + A.run + " with a state preamble (lines of the run restated just before the window)"})
with open(os.path.join(dst, "meta.json"), "w") as fh:
    json.dump(meta, fh, indent=1)
if os.path.isdir(os.path.join(src, "frames")) and not os.path.exists(os.path.join(dst, "frames")):
    os.symlink(os.path.join(src, "frames"), os.path.join(dst, "frames"))
print(json.dumps({"slice": name, "dir": dst, "preamble_lines": n_pre, "lines": n_in, "totes": len(tote_rows), "robots": len(robot_rows),
                  "open_cases": len(open_cases)}))
