#!/usr/bin/env python3
"""floor_eval.py - whole-floor done rate for a mix of kinds, each kind on its own program (qnx3, Dec 13).

  OFF=40 floor_eval.py NAME KIND,KIND,... OUTDIR [--prog kind:skill,...] [--seeds 101,102,103] [--lines 200]

Writes world/scenarios/NAME.json: the 24 SKUs go round-robin over the kinds (SKU s -> kinds[s % len]).
Runs run_dev.sh per seed (3 cells, net chooser, motion none, SIMULATED world, Linux build of vr_cell) with every
named skill process up and VERRA_SKILL_MAP routing each SKU of a kind to that kind's skill; kinds without --prog
use the built-in ladder. Scores every order line: OUTDIR/floor.json {done, done_lo, done_hi, lines, per_kind{...}}.
"""
import argparse, json, math, os, subprocess, sys

V = os.environ.get("VERRA_ROOT", (os.environ.get("VERRA_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))); C = V + "/cell"

def wil(k, n):
    if n == 0: return 0.0, 0.0
    p = k / n; z = 1.96; d = 1 + z * z / n; c = (p + z * z / (2 * n)) / d; h = z * math.sqrt(p * (1 - p) / n + z * z / (4 * n * n)) / d
    return round(c - h, 4), round(c + h, 4)

ap = argparse.ArgumentParser(); ap.add_argument("name"); ap.add_argument("kinds"); ap.add_argument("out")
ap.add_argument("--prog", default=""); ap.add_argument("--seeds", default="101,102,103"); ap.add_argument("--lines", type=int, default=200)
a = ap.parse_args()
assert a.name.isidentifier()
kinds = a.kinds.split(","); prog = dict(x.split(":") for x in a.prog.split(",") if x)
skus = [kinds[s % len(kinds)] for s in range(24)]
json.dump(dict(name=a.name, about="timeline floor: car_factory goods plus new kinds, SKUs round-robin over %d kinds" % len(kinds), skus=skus),
          open(f"{V}/world/scenarios/{a.name}.json", "w"), indent=1)
os.makedirs(a.out, exist_ok=True)
env = dict(os.environ)
if prog:
    env["SKILL_BINS"] = " ".join(f"{C}/build/linux/skills/{p}:{p}" for p in sorted(set(prog.values())))
    env["SKILL_MAP"] = ",".join(f"{s}:{prog[k]}" for s, k in enumerate(skus) if k in prog)
n = ok = first = 0; per = {}
for seed in a.seeds.split(","):
    tag = f"floor_{a.name}_{seed}"
    subprocess.run(["bash", f"{C}/tools/run_dev.sh", tag, str(a.lines), "3", "--grasp net --motion none",
                    f"--seed {seed} --scenario {a.name}"], env=env, stdout=subprocess.DEVNULL, check=True)
    for l in open(f"{C}/runs/{tag}/telemetry.jsonl"):
        m = json.loads(l)
        if m.get("src") == "cell" and m.get("k") == "pick":
            k = skus[m["sku"]] if isinstance(m.get("sku"), int) and 0 <= m["sku"] < 24 else "?"
            d = per.setdefault(k, dict(lines=0, ok=0, first=0, by_skill=0))
            d["lines"] += 1; d["ok"] += bool(m["ok"]); d["first"] += bool(m["ok"]) and m["tries"] == 1
            d["by_skill"] += m.get("skill", "builtin") != "builtin"
            n += 1; ok += bool(m["ok"]); first += bool(m["ok"]) and m["tries"] == 1
lo, hi = wil(ok, n)
for k, d in per.items():
    d["done"] = round(d["ok"] / d["lines"], 4); d["done_lo"], d["done_hi"] = wil(d["ok"], d["lines"])
res = dict(name=a.name, kinds=kinds, programs=prog, seeds=a.seeds, lines=n, done=round(ok / max(n, 1), 4), done_lo=lo, done_hi=hi,
           first_try=round(first / max(n, 1), 4), exceptions=n - ok, per_kind=per,
           platform="Linux build of vr_cell, simulated world, 3 cells, net chooser, motion none, fully automated")
json.dump(res, open(a.out + "/floor.json", "w"), indent=1)
print("%s: %d lines, done %.1f%% [%.1f, %.1f], %d exceptions; programs %s" % (a.name, n, 100 * res["done"], 100 * lo, 100 * hi, n - ok, prog or "built-in"))
