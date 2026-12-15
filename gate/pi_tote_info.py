#!/usr/bin/env python3
"""pi_tote_info.py TOTE - qnx2 Dec 14, runs on the Linux host. One problem-shelf tote of the Pi floor, from the floor's own records
only (never from a visitor): its item kind, the arm that gave up on it, the arm's event lines for the tasks on that tote
(the incident record an agent reads), and the program the brain runs for that kind now. JSON on stdout."""
import glob, json, os, subprocess, sys

tote = int(sys.argv[1])
runs = sorted(d for d in glob.glob(((os.environ.get("VERRA_ROOT") or os.path.dirname(os.path.dirname(os.path.abspath(__file__)))) + "/runs_pi/2*")) if os.path.isdir(d))[-2:]
files = [os.path.join(d, "telemetry.jsonl") for d in runs if os.path.exists(os.path.join(d, "telemetry.jsonl"))]
out = {"tote": tote, "kind": None, "arm": None, "sku": None, "evidence": [], "skill_now": "builtin"}
tasks = []; failed = []
for f in files:                                                  # grep first: the files are large
    r = subprocess.run(["grep", "-a", "-E", f'"tote": ?{tote}[,}}]|"k": ?"skill"', f], capture_output=True, text=True, errors="replace")
    for line in r.stdout.splitlines():
        try: m = json.loads(line)
        except ValueError: continue
        if m.get("src") == "brain" and m.get("k") == "exception" and m.get("tote") == tote:
            out.update(kind=m.get("kind"), arm=m.get("arm"), sku=m.get("sku"))
        elif m.get("src") == "cell" and m.get("tote") == tote and m.get("task") is not None:
            if m["task"] not in tasks: tasks.append(m["task"])
            if m.get("k") == "pick" and (not m.get("ok") or m.get("exception")): failed.append(m["task"])
        if m.get("src") == "brain" and m.get("k") == "skill" and m.get("kind"):
            out.setdefault("_skill", {})[m["kind"]] = m.get("name") or "builtin"
tasks = (list(dict.fromkeys(failed)) or tasks)[-6:]
if tasks:
    pat = "|".join(f'"task": ?{t}[,}}]' for t in tasks)
    for f in files:
        r = subprocess.run(["grep", "-a", "-E", pat, f], capture_output=True, text=True, errors="replace")
        for line in r.stdout.splitlines():
            try: m = json.loads(line)
            except ValueError: continue
            if m.get("src") == "cell" and m.get("k") in ("trace", "vision", "pick"):
                out["evidence"].append(json.dumps({k: m[k] for k in m if k not in ("rx", "t")})[:400])
out["evidence"] = out["evidence"][-40:]
out["skill_now"] = (out.pop("_skill", {}) or {}).get(out["kind"], "builtin")
print(json.dumps(out))
