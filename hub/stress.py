"""Stress-test results for the page (ANALYZE > Stress test).

If qnx2's combined file brain/bench/ramp/stress.json exists it is served as it is. Otherwise the same shape is built
from the raw repeat files brain/bench/ramp/r<N>/*.ramp ("RAMPSTART {json}" / "RAMP {json}" lines written by vr_ramp)
and the fixed protocol (PROTOCOL_*.md). Only finished .ramp files are read; a guest still running writes to its own
serial log, not here. Thresholds are the three pre-declared in the protocol; every number comes from the files.
Python 3 standard library only.
"""
import glob, json, os, re

ARMS = {  # vr_ramp arm name -> page arm (labels from Fable, Dec 13)
    "qnx-fifo": {"id": "qnx", "label": "QNX 8.0", "target": "qnx-kvm", "prio": "as shipped"},
    "linux-default": {"id": "linux", "label": "Regular Linux", "target": "linux", "prio": "default"},
    "linux-fifo": {"id": "linux_fifo", "label": "Linux, real-time priorities", "target": "linux", "prio": "fifo"},
}
THRESHOLDS = {"late_share": 0.01, "stop_react_ms": 100, "contacts": 0}   # PROTOCOL_20261213.md "Breaks"
_CACHE = {"key": None, "data": None}


def _num(v):
    return isinstance(v, (int, float)) and not isinstance(v, bool)


def _verdict(r):
    why = []
    if _num(r.get("stop_react_max_ms")) and r["stop_react_max_ms"] > THRESHOLDS["stop_react_ms"]:
        why.append("person-stop %.0f ms > %d ms" % (r["stop_react_max_ms"], THRESHOLDS["stop_react_ms"]))
    if _num(r.get("late_share")) and r["late_share"] > THRESHOLDS["late_share"]:
        why.append("%.1f%% of cycles late > 1%%" % (100 * r["late_share"]))
    if _num(r.get("contacts")) and r["contacts"] > THRESHOLDS["contacts"]:
        why.append("%d contact%s" % (r["contacts"], "" if r["contacts"] == 1 else "s"))
    return ("breaks", "; ".join(why)) if why else ("holds", "")


def _protocol(base):
    out = {}
    files = sorted(glob.glob(os.path.join(base, "PROTOCOL_*.md")))
    if not files:
        return out
    out["protocol"] = os.path.basename(files[-1])
    try:
        txt = open(files[-1], encoding="utf-8", errors="replace").read()
    except OSError:
        return out
    m = re.search(r"Linux (\S+) stock kernel", txt)
    if m:
        out["kernel"] = m.group(1)
    m = re.search(r"(\d+) vCPU, (\d+) GB RAM", txt)
    if m:
        out["guest"] = "%s vCPU, %s GB RAM" % (m.group(1), m.group(2))
    if re.search(r"Not tested: PREEMPT_RT", txt):
        out["not_tested"] = "a real-time-patched Linux kernel was not tested"
    return out


def build(base):
    """-> dict in the stress shape, or None when there are no results."""
    raw = _raw(base)
    combined = os.path.join(base, "stress.json")
    if os.path.isfile(combined):
        try:
            with open(combined) as fh:
                d = json.load(fh)
        except (OSError, ValueError):
            d = None                                   # mid-rewrite or broken: fall back to the raw files
        d = _normalise(d) if isinstance(d, dict) else None
        # the combined file wins only when it is in the agreed shape and holds at least as many finished steps
        if d and (not raw or len(d["results"]) >= len(raw["results"])):
            return d
        if d and raw:
            # raw files are ahead (a repeat finished since qnx2 last wrote stress.json): keep qnx2's definition-2 judgement
            # for the steps it covers; newer steps carry none until qnx2 judges them (the page leaves them out of the sentence)
            j = {(r.get("arm"), r.get("step"), r.get("repeat")): r for r in d["results"]}
            for r in raw["results"]:
                q = j.get((r["arm"], r["step"], r["repeat"]))
                if q:
                    for kk in ("def2_stops_working", "def2_status", "def2_why"):
                        if kk in q:
                            r[kk] = q[kk]
            raw["source"] = "raw .ramp files, definition 2 from stress.json where it has judged the step"
    return raw


def _normalise(d):
    """qnx2's stress.json -> the agreed shape, or None if it cannot be read as one. Tolerates the first (Dec 13 02:38)
    format: arms as an object keyed by vr_ramp names, results with def1_breaks/def1_why, no thresholds or steps."""
    res = d.get("results")
    if not isinstance(res, list) or not res:
        return None
    arms_in = d.get("arms")
    if isinstance(arms_in, dict):
        arms = [dict(ARMS[k], note=v) for k, v in arms_in.items() if k in ARMS]
    elif isinstance(arms_in, list):
        arms = [a for a in arms_in if isinstance(a, dict) and a.get("id")]
    else:
        arms = []
    idmap = {k: v["id"] for k, v in ARMS.items()}
    out = []
    for r in res:
        if not isinstance(r, dict) or not isinstance(r.get("step"), int):
            continue
        r = dict(r); r["arm"] = idmap.get(r.get("arm"), r.get("arm"))
        if r.get("verdict") not in ("holds", "breaks"):
            r["verdict"], r["why"] = _verdict(r)      # always judged by the three pre-declared limits
        out.append(r)
    if not out:
        return None
    known = {a["id"] for a in arms}
    for r in out:
        if r["arm"] not in known:
            src = next((v for v in ARMS.values() if v["id"] == r["arm"]), {"id": r["arm"], "label": r["arm"], "target": "", "prio": ""})
            arms.append(dict(src)); known.add(r["arm"])
    order = ["qnx", "linux", "linux_fifo"]
    arms.sort(key=lambda a: order.index(a["id"]) if a["id"] in order else 9)
    steps = d.get("load_steps") if isinstance(d.get("load_steps"), list) else [
        {"step": st, "workers_per_vcpu": st, "label": "idle" if not st else "%d busy worker%s per vCPU" % (st, "" if st == 1 else "s")}
        for st in sorted({r["step"] for r in out})]
    nd = dict(d); nd.update({"arms": arms, "results": out, "load_steps": steps, "thresholds": d.get("thresholds") if isinstance(d.get("thresholds"), dict) else THRESHOLDS,
                             "repeats": d.get("repeats") or len({r.get("repeat") for r in out}), "source": d.get("source") or "stress.json"})
    if isinstance(nd.get("not_tested"), str) and nd["not_tested"] == "PREEMPT_RT":
        nd["not_tested"] = "a real-time-patched Linux kernel was not tested"
    if "kernel" not in nd:
        nd["kernel"] = next((m.group(1) for a in arms for m in [re.search(r"Linux (\S+) stock kernel", a.get("note", ""))] if m), None)
    if "robots" not in nd:
        nd["robots"] = None
    return nd


def _raw(base):
    files = sorted(glob.glob(os.path.join(base, "r[0-9]*", "*.ramp")))
    if not files:
        return None
    key = tuple((f, os.path.getmtime(f), os.path.getsize(f)) for f in files)
    if _CACHE["key"] == key:
        return _CACHE["data"]
    results, arms, robots = [], [], None
    for f in files:
        try:
            lines = open(f, encoding="utf-8", errors="replace").read().splitlines()
        except OSError:
            continue
        for ln in lines:
            tag, _, js = ln.partition(" ")
            if tag not in ("RAMP", "RAMPSTART"):
                continue
            try:
                m = json.loads(js)
            except ValueError:
                continue
            arm = ARMS.get(m.get("arm"))
            if not arm:
                continue
            if arm not in arms:
                arms.append(arm)
            if tag == "RAMPSTART":
                robots = m.get("robots", robots)
                continue
            s = m.get("summary") or {}
            rl = s.get("robot_late_us") or {}
            sr = s.get("stop_react_ms") or {}
            r = {"arm": arm["id"], "step": m.get("step"), "repeat": m.get("repeat"), "workers_total": m.get("workers"),
                 "lines_done": s.get("lines_done"), "lines_per_hour": s.get("lines_per_hour_sim"),
                 "robot_late_p99_us": rl.get("p99"), "robot_late_max_us": rl.get("max"), "late_share": rl.get("over_period_frac"),
                 "status_age_max_ms": s.get("status_age_max_ms"), "lease_holds": s.get("lease_holds"), "sep_stops": s.get("sep_stops"),
                 "stop_react_p99_ms": sr.get("p99"), "stop_react_max_ms": sr.get("max"), "stop_n": sr.get("n"),
                 "contacts": s.get("collisions"), "min_sep_m": s.get("min_sep_m"), "elapsed_s": s.get("elapsed_real_s"),
                 "file": os.path.relpath(f, base)}
            r["verdict"], r["why"] = _verdict(r)
            results.append(r)
    if not results:
        return None
    order = [a for a in ("qnx", "linux", "linux_fifo")]
    arms.sort(key=lambda a: order.index(a["id"]))
    load_steps = []
    for st in sorted({r["step"] for r in results if isinstance(r["step"], int)}):
        # vr_ramp: "step" = busy workers per vCPU (protocol: 0, 1, 2, 4, 8), "workers" = their total over the guest's vCPUs
        tot = next((r["workers_total"] for r in results if r["step"] == st and r["workers_total"] is not None), None)
        load_steps.append({"step": st, "workers_per_vcpu": st, "workers_total": tot,
                           "label": "idle" if not st else "%d busy worker%s per vCPU" % (st, "" if st == 1 else "s")})
    started = None
    try:
        meta_host = os.path.join(sorted(glob.glob(os.path.join(base, "r[0-9]*")))[0], "meta_host.json")
        with open(meta_host) as fh:
            started = json.load(fh).get("started")
    except (OSError, ValueError, IndexError):
        pass
    d = {"test": "stress", "started_utc": started, "host": "KVM guest, one at a time", "repeats": len({r["repeat"] for r in results}),
         "robots": robots, "load_steps": load_steps, "thresholds": THRESHOLDS, "arms": arms, "results": results,
         "source": "raw .ramp files (combined stress.json not written yet)"}
    d.update(_protocol(base))
    _CACHE["key"], _CACHE["data"] = key, d
    return d
