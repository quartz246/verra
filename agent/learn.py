#!/usr/bin/env python3
"""learn.py - the learning loop over fast simulated shifts (development build, NOT the QNX floor).

  learn.py --base gen0d [--rounds 3] [--top 3] [--quick-seeds 1-6] [--quick-hours 2]

One round:
  1. read the last generation's ranked failures (qnx2's failures.json: order lines lost per class);
  2. for the top item kinds on the problem shelf, the engineer agent writes or improves that kind's pick program
     (same case runner as the live floor: its own gate against the program in use, then the reviewer agent);
  3. every program that got through is tried on a short batch of shifts against the same seeds without it and is
     kept only if that kind's problem-shelf lines go down and the floor's finished lines do not;
  4. the next generation = the last one plus what was kept; it runs on the full seeds;
  5. learning.json gets one more generation (for the chart).
Nothing here touches the live floor. Agent telemetry is not sent to the hub (VERRA_HUB points nowhere).
"""
import argparse, json, os, re, shutil, subprocess, sys, time
os.environ.setdefault("VERRA_HUB", "127.0.0.1:9")
FAST = os.path.expanduser("~/verra-fast")
os.environ.setdefault("VERRA_LOCAL", FAST + "/verra")
import ops

GENS = FAST + "/fast/gens"; LEARN = FAST + "/learn"; SK = LEARN + "/skills"
OUT = LEARN + "/learning.json"

def log(*a): print(time.strftime("%H:%M:%S"), *a, flush=True)
def jload(p): return json.load(open(p))
def run_gen(d):
    log("running generation", os.path.basename(d))
    r = subprocess.run([FAST + "/brain/tools/fastgen.sh", d], capture_output=True, text=True)
    open(d + "/learn_fastgen.out", "w").write(r.stdout[-4000:] + r.stderr[-4000:])
    return r.returncode == 0 and os.path.exists(d + "/summary.json")
def cmp(a, b):
    o = b + "/cmp_vs_" + os.path.basename(a) + ".json"
    subprocess.run([sys.executable, FAST + "/brain/tools/fastcmp.py", a, b, "--out", o], capture_output=True, text=True)
    return jload(o) if os.path.exists(o) else {}
def metric(c, name):
    """one metric of a fastcmp result, tolerant of its exact layout"""
    m = (c.get("metrics") or c).get(name) or {}
    return m if isinstance(m, dict) else {}
def gen_dir(name, gj):
    d = os.path.join(GENS, name); os.makedirs(d, exist_ok=True); json.dump(gj, open(d + "/gen.json", "w"), indent=1); return d
def stat(s, k):
    v = s.get(k) or {}
    return {"mean": v.get("mean"), "ci95": v.get("ci95")} if isinstance(v, dict) else {"mean": v, "ci95": None}
def publish(L):
    json.dump(L, open(OUT, "w"), indent=1)
    subprocess.run(["rsync", "-a", OUT, os.environ.get("VERRA_SIM_HOST", "localhost") + ":" + os.environ.get("VERRA_SIM_PATH", "verra") + "/agent/learning/learning.json"], capture_output=True)
def gen_entry(g, d, kept, dropped):
    s = jload(d + "/summary.json"); gj = jload(d + "/gen.json")
    return {"gen": g, "dir": os.path.basename(d), "lines": stat(s, "lines"), "shelf": stat(s, "lines_to_shelf"),
            "shelf_by_kind": {k: stat(s.get("shelf_by_kind", {}), k) for k in (s.get("shelf_by_kind") or {})},
            "orders": stat(s, "orders_shipped"), "contacts": stat(s, "contacts"), "kept": kept, "dropped": dropped,
            "programs": gj.get("skills", {}), "seeds": gj.get("seeds"), "hours": gj.get("hours"), "shifts": s.get("shifts")}

def build_local(name, src):
    """the program built in the local gate kit, so a later program for the same kind can be gated against it"""
    return subprocess.run(f"cd {FAST}/verra/cell && make -s skill SKILL={src}", shell=True, capture_output=True, text=True).returncode == 0

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--base", required=True); ap.add_argument("--rounds", type=int, default=3); ap.add_argument("--top", type=int, default=3)
    ap.add_argument("--quick-seeds", default="1-6"); ap.add_argument("--quick-hours", type=float, default=2); ap.add_argument("--start", type=int, default=1)
    a = ap.parse_args()
    os.makedirs(SK, exist_ok=True)
    if not os.path.exists(LEARN + "/common"): os.symlink(FAST + "/verra/common", LEARN + "/common")
    subprocess.run(["ssh", os.environ.get("VERRA_SIM_HOST", "localhost"), "mkdir -p ~/" + os.environ.get("VERRA_SIM_PATH", "verra") + "/agent/learning"], capture_output=True)
    prev = os.path.join(GENS, a.base)
    L = jload(OUT) if os.path.exists(OUT) and a.start > 1 else {
        "note": "Fast simulated eight-hour shifts, development build, not the QNX floor. Same seeds in every generation.",
        "generations": [gen_entry(0, prev, [], [])]}
    publish(L)
    for g in range(a.start, a.start + a.rounds):
        gj = jload(prev + "/gen.json"); fj = jload(prev + "/failures.json")
        full = dict(gj); kept, dropped = [], []
        classes = [c for c in fj.get("classes", []) if str(c.get("class", "")).startswith("shelf:") and c.get("lines_lost", 0) > 0][:a.top]
        log("round", g, "top classes:", [(c["class"], c["lines_lost"]) for c in classes])
        if not classes: log("nothing on the problem shelf to fix; stopping"); break
        qgj = dict(gj); qgj["seeds"] = a.quick_seeds; qgj["hours"] = a.quick_hours
        qb = gen_dir(f"g{g}_quickbase", qgj)
        if not run_gen(qb): log("quick baseline failed"); break
        for c in classes:
            kind = c["class"].split(":", 1)[1]; cur = (gj.get("skills") or {}).get(kind); cur_src = (gj.get("skill_src") or {}).get(cur) if cur else None
            name = f"{kind}_g{g}"
            ev = [f"In {fj.get('shifts', '?')} simulated eight-hour shifts, {c['lines_lost']} order lines of {kind} ended on the problem shelf."] + \
                 [json.dumps(e) for e in c.get("examples", [])[:8]]
            log("case:", kind, "in use:", cur or "built-in")
            if cur_src: build_local(cur, cur_src)
            try:
                res = ops.run_case(kind, cur or "builtin", mode="shelf", deploy=False, evidence=ev, tries=6, off=60, name=name, base_src=cur_src)
            except Exception as e:
                res = None; log("case error:", repr(e)[:300])
            if not (res and res.get("passed") and res.get("approved") and res.get("src")):
                dropped.append({"type": "program", "kind": kind, "name": name, "why": "the agents did not get a program through their own gate and review"}); continue
            code = re.sub(rb'"([./]*common/)?verra_skill\.h"', b'"../common/verra_skill.h"', open(res["src"], "rb").read())
            src = os.path.join(SK, name + ".c"); open(src, "wb").write(code)
            tgj = dict(qgj); tgj["skills"] = dict(qgj.get("skills") or {}, **{kind: name}); tgj["skill_src"] = dict(qgj.get("skill_src") or {}, **{name: src})
            qt = gen_dir(f"g{g}_try_{kind}", tgj)
            if not run_gen(qt):
                dropped.append({"type": "program", "kind": kind, "name": name, "why": "the trial shifts did not finish"}); continue
            cj = cmp(qb, qt); ms, ml = metric(cj, "shelf:" + kind), metric(cj, "lines")
            ok = ms.get("verdict") == "better" and ml.get("verdict") != "worse"
            why = f"problem-shelf lines of {kind} per shift: {ms.get('mean_diff', ms.get('mean'))} ({ms.get('verdict')}); finished lines: {ml.get('mean_diff', ml.get('mean'))} ({ml.get('verdict')}); agents' gate: {res.get('gate', '')[:160]}"
            log(("KEEP " if ok else "DROP ") + name, why)
            (kept if ok else dropped).append({"type": "program", "kind": kind, "name": name, "why": why})
            if ok:
                full["skills"] = dict(full.get("skills") or {}, **{kind: name}); full["skill_src"] = dict(full.get("skill_src") or {}, **{name: src})
        nd = gen_dir(f"gen{g}", full) if kept else None
        if not kept:
            log("round", g, "kept nothing"); L["generations"].append(dict(L["generations"][-1], gen=g, kept=[], dropped=dropped, dir=None, note="no change kept; same floor as the generation before")); publish(L); continue
        if not run_gen(nd): log("generation", g, "did not finish"); break
        e = gen_entry(g, nd, kept, dropped); e["vs_prev"] = {k: metric(cmp(prev, nd), k) for k in ("lines", "lines_to_shelf", "orders")}
        L["generations"].append(e); publish(L); prev = nd
        log("generation", g, "done: lines", e["lines"], "shelf", e["shelf"])
    log("learning loop finished;", OUT)

if __name__ == "__main__":
    main()
