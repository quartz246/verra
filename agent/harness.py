#!/usr/bin/env python3
"""harness.py - runs the engineer agent (an AI agent, headless CLI) on one adaptation job.

  harness.py skill <kind> "<catalogue line>" [--version N] [--tries 6] [--picks 60] [--seeds 21,22]
             [--control <deployed skill name>] [--base <skill .c on VERRA_SIM_HOST>]     (qnx3, Dec 13: self-improvement rounds)
  --control: the gate's control arm runs that deployed skill instead of the built-in chooser (round N vs round N-1).
  --base:    that skill's source goes into the sandbox as current_skill.c (the program the cell runs now).

The agent gets a sandbox with: the frozen skill header, one example skill, the task, and ONE command, ./gate.
It cannot deploy. This harness deploys only a file whose last gate passed, and reports everything as telemetry.
Runs on the main workstation (the owner's CLI login); build and simulator run on VERRA_SIM_HOST over ssh.
"""
import argparse, hashlib, json, os, shlex, socket, subprocess, sys, time, textwrap
AGENT_MODEL = os.environ.get("AGENT_MODEL", "")   # the agent model, set where it runs

FLEET = os.environ.get("VERRA_SIM_HOST", "localhost")   # ssh host that has this repo built and the simulator (see docs)
VERRA = os.environ.get("VERRA_SIM_PATH", "verra")        # repo path on that host, relative to its home
HUB = os.environ.get("VERRA_HUB", "127.0.0.1:9610")
HERE = os.path.dirname(os.path.abspath(__file__))

def tele(k_, **kw):
    """one telemetry line to the hub (src agent); never fatal"""
    d = dict(t=time.monotonic_ns(), src="agent", k=k_, **kw)
    try:
        h, p = HUB.split(":"); s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.sendto(json.dumps(d).encode()[:1300], (h, int(p))); s.close()
    except OSError:
        pass
    return d

def ssh(cmd, **kw):
    return subprocess.run(["ssh", FLEET, cmd], capture_output=True, text=True, **kw)

TASK = """\
# Your job: write a pick program ("skill") for one kind of item

You are the engineer for a robot picking cell. {intro} Write ONE C file, `skill.c`, that implements

    int skill_plan(const vr_frame_t *f, const vr_cand_t *cands, int ncand, vr_plan_t *out);

exactly as described in `verra_skill.h` (read its top comment first: it is the whole contract, including what
each tool can physically hold). `example_hose_coil_v1.c` is a working skill for a different item.{base_line}

## The item
{catalogue}

## What you have
- `verra_skill.h`    the interface, the limits, the helper functions you may call (vs_*).
- `example_hose_coil_v1.c`   a skill that passed the gate for hose coils.
- `./gate`           the only command you can run. `./gate` builds `skill.c` for the cell, runs it in the
                     simulator against {vs} on the same totes, and prints both results and a
                     verdict line `VERDICT pass|fail: reason`. One run takes about a minute. You have at most
                     {tries} runs - read each result and think before the next one.
{field}
## Rules
- Only `skill.c`. Include the header as `#include "verra_skill.h"`. No includes beyond it, `<math.h>`, `<string.h>`, `<stdint.h>`. No I/O, no malloc,
  no globals that persist (use f->state if you need memory). Under about 150 lines.
- Your code runs as its own process next to a robot arm. The cell checks and clamps everything you return and
  throws away late or out-of-range answers; three bad answers in a row and your skill is unloaded.
- You pass when your skill finishes at least as many lines as {vs}, is a CLEAR win (at least 10%
  fewer tries per line, or a done rate clearly above the control's), and the cell dropped none of your attempts.
  A result within noise does not pass.
- Stop as soon as a gate run says `VERDICT pass`. Then reply with three lines: what the item needed, what your
  skill does, and the numbers from the passing run. If you run out of tries, say what you learned.
"""

GATE = """\
#!/bin/bash
# ./gate - build skill.c and try it in the simulator against the built-in chooser. The only command you have.
cd "$(dirname "$0")"
[ -f skill.c ] || {{ echo "skill.c does not exist (no gate run used)"; exit 1; }}
N=$(( $(cat .tries 2>/dev/null || echo 0) + 1 ))
if [ $N -gt {tries} ]; then echo "No gate runs left ({tries} used)."; exit 1; fi
echo $N > .tries
cp skill.c .try_$N.c
sed -E 's#"([./]*common/)?verra_skill\.h"#"../../../common/verra_skill.h"#' skill.c > .send.c
scp -q .send.c {fleet}:{verra}/agent/work/{job}/{name}.c || {{ echo "could not reach the build machine"; exit 1; }}
if [ -f tool.json ]; then scp -q tool.json {fleet}:{verra}/agent/work/{job}/{name}.tool.json; cp tool.json .try_$N.tool.json; else ssh {fleet} rm -f {verra}/agent/work/{job}/{name}.tool.json; fi
[ -f tool.json ] && cp tool.json .try_$N.tool.json
OUT=$(ssh {fleet} 'cd ~/{verra}/cell && CONTROL_SKILL={control} OFF={off} nice -n 10 timeout 400 bash tools/skill_gate.sh ../agent/work/{job}/{name}.c {kind} {picks} {seeds} 2>&1' | tail -60)
echo "$OUT" | grep -v '^GATE ' | tail -40
echo "$OUT" | grep '^GATE ' | tail -1 | sed 's/^GATE //' > .gate_$N.json
export GATE_TIMING="$(echo "$OUT" | grep -E '^[[:space:]]*TIMING ' | tail -1 | sed -E 's/^[[:space:]]+//')"
python3 - "$N" <<'P'
import json, sys, os
n = sys.argv[1]
try: g = json.load(open(f".gate_{{n}}.json"))
except Exception: g = {{"build": False}}
why = []
if not g.get("build"): ok = False; why.append("it did not build - read the compiler output above")
elif g.get("tool_refused"): ok = False; why.append("the cell refused your tool: " + str(g["tool_refused"]))
else:
    c, s, fz = g["control"], g["skill"], g.get("fence", {{}})
    ok = True
    if g.get("skill_lines_planned", 0) < s["lines"] * 0.9: ok = False; why.append("your skill answered for too few lines (late, crashed or returned 0)")
    if fz.get("dropped_attempts", 0) > 0: ok = False; why.append(f"the cell dropped {{fz['dropped_attempts']}} of your attempts as out of range")
    if s["done"] < c["done"]: ok = False; why.append(f"finished {{s['done']*100:.0f}}% of lines, the control finishes {{c['done']*100:.0f}}%")
    better_tries = s["tries_per_line"] <= 0.90 * c["tries_per_line"]
    better_done = s["done_ci"][0] > c["done"]            # the skill's lower confidence bound beats the built-in's rate
    if not (better_tries or better_done): ok = False; why.append(f"not a clear win: {{s['tries_per_line']:.2f}} tries per line vs {{c['tries_per_line']:.2f}} (need 10% fewer), done {{s['done']*100:.0f}}% vs {{c['done']*100:.0f}}% (or a done rate clearly above the control's)")
    tm = os.environ.get("GATE_TIMING", "")
    if "FAIL" in tm: ok = False; why.append("answers too slow for the cell: " + tm.replace("TIMING ", ""))
    g["timing"] = tm
    if ok: why.append(f"done {{s['done']*100:.0f}}% vs {{c['done']*100:.0f}}%, tries per line {{s['tries_per_line']:.2f}} vs {{c['tries_per_line']:.2f}}, exceptions {{s['exceptions']}} vs {{c['exceptions']}}")
g["pass"] = ok; g["why"] = "; ".join(why); g["try"] = int(n)
json.dump(g, open(f".gate_{{n}}.json", "w"))
print(f"VERDICT {{'pass' if ok else 'fail'}}: {{g['why']}}   (gate run {{n}} of {tries})")
P
"""

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("what", choices=["skill"])
    ap.add_argument("kind"); ap.add_argument("catalogue")
    ap.add_argument("--version", type=int, default=1); ap.add_argument("--tries", type=int, default=6)
    ap.add_argument("--picks", type=int, default=60); ap.add_argument("--seeds", default="21,22")
    ap.add_argument("--field", default="", help="folder on VERRA_SIM_HOST with field data to copy into the sandbox")
    ap.add_argument("--model", default=AGENT_MODEL); ap.add_argument("--no-deploy", action="store_true")
    ap.add_argument("--off", type=int, default=60, help="qnx3 dev port offset for the gate's simulator (0/20/40/60), for parallel jobs")
    ap.add_argument("--control", default="", help="deployed skill name the gate compares against (default: built-in chooser)")
    ap.add_argument("--base", default="", help="path on VERRA_SIM_HOST of the skill the cell runs now; copied in as current_skill.c")
    a = ap.parse_args()
    job = time.strftime("%Y%m%d-%H%M%S") + "-" + a.kind
    # never overwrite a deployed version: take the next free version number
    taken = ssh(f"ls ~/{VERRA}/skills/ 2>/dev/null").stdout.split()
    while f"{a.kind}_v{a.version}.c" in taken: a.version += 1
    name = f"{a.kind}_v{a.version}"
    box = os.path.join(HERE, "jobs", job); os.makedirs(box)
    ssh(f"mkdir -p ~/{VERRA}/agent/work/{job}")
    subprocess.run(["scp", "-q", f"{FLEET}:{VERRA}/common/verra_skill.h", os.path.join(box, "verra_skill.h")], check=True)
    subprocess.run(["scp", "-q", f"{FLEET}:{VERRA}/cell/skills/hose_coil_v1.c", os.path.join(box, "example_hose_coil_v1.c")], check=True)
    field = ""
    if a.field:
        subprocess.run(["scp", "-qr", f"{FLEET}:{a.field}", os.path.join(box, "field")], check=True)
        field = "- `field/`           what the cell saw and tried on this item so far (read `field/README.md`).\n"
    base_line = ""
    if a.base:
        subprocess.run(["scp", "-q", f"{FLEET}:{a.base}", os.path.join(box, "current_skill.c")], check=True)
        base_line = ("\n`current_skill.c` is the program the cell runs for THIS item now (the last version that passed the gate). "
                     "The gate compares your `skill.c` against it, so start from it and fix what still fails.")
    vs = "the program in use now (`current_skill.c`)" if a.control else "the built-in chooser"
    intro = ("The cell already runs a program for this item (`current_skill.c`), but lines still fail or take too many tries."
             if a.control else "A new kind of item is arriving and the cell's built-in\nchooser handles it badly.")
    open(os.path.join(box, "TASK.md"), "w").write(TASK.format(catalogue=a.catalogue, tries=a.tries, field=field, vs=vs, intro=intro, base_line=base_line))
    g = os.path.join(box, "gate")
    open(g, "w").write(GATE.format(tries=a.tries, fleet=FLEET, verra=VERRA, job=job, name=name, kind=a.kind, picks=a.picks, seeds=a.seeds, control=a.control, off=a.off))
    os.chmod(g, 0o755)
    tele("start", job=job, kind=a.kind, model=a.model, tries_max=a.tries, control=a.control or "builtin")
    t0 = time.time()
    cmd = ["claude", "-p", "Read TASK.md and do the job it describes.", *(["--model", a.model] if a.model else []),
           "--output-format", "stream-json", "--verbose", "--permission-mode", "acceptEdits",
           "--tools", "Read,Write,Edit,Bash,Grep,Glob", "--allowedTools", "Bash(./gate)", "Read", "Write", "Edit", "Grep", "Glob",
           "--disallowedTools", "Agent", "WebFetch", "WebSearch", "--setting-sources", "", "--strict-mcp-config"]
    log = open(os.path.join(box, "agent.jsonl"), "w")
    seen = set()
    p = subprocess.Popen(cmd, cwd=box, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    final = ""
    for line in p.stdout:
        log.write(line); log.flush()
        try: ev = json.loads(line)
        except ValueError: continue
        if ev.get("type") == "result": final = ev.get("result", "")
        for n in range(1, a.tries + 1):                      # report each gate run as it lands
            f = os.path.join(box, f".gate_{n}.json")
            if n not in seen and os.path.exists(f):
                try: gj = json.load(open(f))
                except ValueError: continue
                if "pass" not in gj: continue
                seen.add(n)
                tele("gate", job=job, kind=a.kind, **{"try": n}, **{"pass": gj["pass"]}, why=gj["why"][:200],
                     rate_new=(gj.get("skill") or {}).get("done"), rate_old=(gj.get("control") or {}).get("done"),
                     tries_new=(gj.get("skill") or {}).get("tries_per_line"), tries_old=(gj.get("control") or {}).get("tries_per_line"))
                print("gate", n, gj["pass"], gj["why"], flush=True)
    p.wait()
    gates = [json.load(open(os.path.join(box, f".gate_{n}.json"))) for n in sorted(seen)]
    passed = [x for x in gates if x.get("pass")]
    res = dict(job=job, kind=a.kind, name=name, seconds=round(time.time() - t0), gate_runs=len(gates), passed=bool(passed), final=final)
    if passed and not a.no_deploy:
        n = passed[-1]["try"]; src = os.path.join(box, f".try_{n}.c")
        code = open(src, "rb").read(); sha = hashlib.sha256(code).hexdigest()
        import re
        code = re.sub(rb'"([./]*common/)?verra_skill\.h"', b'"../common/verra_skill.h"', code)
        dep = os.path.join(box, name + ".c"); open(dep, "wb").write(code); sha = hashlib.sha256(code).hexdigest()
        subprocess.run(["scp", "-q", dep, f"{FLEET}:{VERRA}/skills/{name}.c"], check=True)
        r = ssh(f"cd ~/{VERRA}/cell && make -s skill SKILL=$HOME/{VERRA}/skills/{name}.c && "
                f"bash -c 'source ~/qnx800/qnxsdp-env.sh >/dev/null 2>&1; make -s skill SKILL=$HOME/{VERRA}/skills/{name}.c TARGET=qnx' && echo BUILT")
        res.update(deployed=("BUILT" in r.stdout), sha256=sha, lines=code.count(b"\n"), build_tail=(r.stdout + r.stderr)[-400:])
        tele("deploy", job=job, kind=a.kind, skill=a.kind, version=a.version, name=name, sha256=sha, lines=res["lines"], built_qnx=res["deployed"])
    json.dump(res, open(os.path.join(box, "result.json"), "w"), indent=1)
    subprocess.run(["rsync", "-a", "--exclude", "field", box + "/", f"{FLEET}:{VERRA}/agent/jobs/{job}/"])
    print(json.dumps(res, indent=1))

if __name__ == "__main__":
    main()
