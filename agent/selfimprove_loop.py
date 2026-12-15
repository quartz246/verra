#!/usr/bin/env python3
"""loop.py - the floor improving itself, round after round, for one item kind (qnx3, Dec 13; owner's yes via Fable:
"yes self improving, needs to show with graph chart").

  loop.py <kind> --off 0|20|40 [--rounds 6]

Round 0 = the built-in picker. Round N (1..6):
  1. field data from running round N-1's program (cell/tools/kind_report.sh, SKILL=<prev>), seed 300+N;
  2. the engineer agent (harness.py: claude -p, sandbox, only ./gate) improves round N-1's program; the gate runs the
     agent's skill against round N-1's program (CONTROL_SKILL) on seeds 21+2(N-1), 22+2(N-1); the harness deploys a
     new version only on a clear win and never overwrites one;
  3. held-out score of whatever program is deployed after the round: seeds 101,102,103 x 200 lines = 600 lines.
A round with no gate pass keeps round N-1's program; its held-out numbers are the same program's (not re-run).
Two rounds in a row without a pass end the kind. Every round is recorded. Output on VERRA_SIM_HOST:
  ~/$VERRA_SIM_PATH/agent/selfimprove/<kind>/round_N/ and <kind>/rounds.json (curve.json is merged from these).
Simulator only: Linux build of vr_cell on the simulated world.
"""
import argparse, json, os, re, subprocess, sys, time

FLEET = os.environ.get("VERRA_SIM_HOST", "localhost"); VERRA = os.environ.get("VERRA_SIM_PATH", "verra"); HERE = os.path.dirname(os.path.abspath(__file__))
CATALOGUE = {
  "shaft": "Gear shaft: a solid steel cylinder, 44 mm in diameter and 250 mm long, 0.95 kg. Shafts lie on their side, "
           "loose, 4 to 6 in a tote, sometimes touching or crossing each other.",
  "polybag": "Crumpled polybag: a soft, wrinkled, slightly porous plastic bag with soft goods inside, about 200 x 150 mm "
             "and up to 50 mm thick, 0.30 kg. Bags lie flat or bunched, 4 to 7 in a tote, overlapping.",
  "tin_lying": "Paint tin on its side: a steel can 110 mm in diameter and 160 mm long, 1.6 kg (heavy), lying on its curved "
               "side, 3 to 5 in a tote, sometimes against each other.",
}

# every other kind: the supplier line from catalogue.json (same file as agent/catalogue.json)
for _k, _v in json.load(open(os.path.join(HERE, "catalogue.json"))).items():
    if not _k.startswith("_"): CATALOGUE.setdefault(_k, _v)

def ssh(cmd, timeout=None):
    return subprocess.run(["ssh", FLEET, cmd], capture_output=True, text=True, timeout=timeout)

def log(kind, msg):
    line = "%s %s %s" % (time.strftime("%F %T"), kind, msg)
    print(line, flush=True)
    open(os.path.join(HERE, "loop_%s.log" % kind), "a").write(line + "\n")

def heldout(kind, prog, outdir, off):
    r = ssh(f"cd ~/{VERRA}/cell && OFF={off} nice -n 10 bash tools/heldout_eval.sh {kind} {prog} ~/{VERRA}/{outdir}", timeout=3600)
    j = ssh(f"cat ~/{VERRA}/{outdir}/heldout.json")
    try:
        return json.loads(j.stdout)
    except ValueError:
        raise RuntimeError("held-out eval failed: " + (r.stdout + r.stderr)[-400:])

def main():
    ap = argparse.ArgumentParser(); ap.add_argument("kind"); ap.add_argument("--off", type=int, required=True)
    ap.add_argument("--rounds", type=int, default=6); ap.add_argument("--tries", type=int, default=6)
    ap.add_argument("--picks", type=int, default=60)
    a = ap.parse_args(); kind = a.kind; base_dir = f"agent/selfimprove/{kind}"
    ssh(f"mkdir -p ~/{VERRA}/{base_dir}")
    rounds = []
    def save():
        tmp = os.path.join(HERE, f"rounds_{kind}.json"); json.dump(rounds, open(tmp, "w"), indent=1)
        subprocess.run(["scp", "-q", tmp, f"{FLEET}:{VERRA}/{base_dir}/rounds.json"], check=True)
    # round 0: built-in picker
    rd = f"{base_dir}/round_0"; ssh(f"mkdir -p ~/{VERRA}/{rd}")
    h = heldout(kind, "builtin", rd, a.off)
    rounds.append(dict(round=0, program="builtin", gate="none", **{k: h[k] for k in ("done", "done_lo", "done_hi", "first_try", "tries_per_line", "exceptions")},
                       agent_s=0, gate_runs=0, loc=0))
    log(kind, f"round 0 builtin held-out done {h['done']:.3f} tries {h['tries_per_line']:.2f} exc {h['exceptions']}"); save()
    prev = None; misses = 0
    for n in range(1, a.rounds + 1):
        rd = f"{base_dir}/round_{n}"; ssh(f"mkdir -p ~/{VERRA}/{rd}")
        # 1. field data from round n-1's program
        fdir = f"~/{VERRA}/cell/field/si_{kind}_r{n}"
        fr = ssh(f"cd ~/{VERRA}/cell && OFF={a.off} SKILL={prev or ''} nice -n 10 bash tools/kind_report.sh {kind} 60 {300 + n} {fdir}", timeout=1800)
        log(kind, f"round {n} field ({prev or 'builtin'}): {fr.stdout.strip().splitlines()[0] if fr.stdout.strip() else fr.stderr[-200:]}")
        # 2. the agent
        seeds = f"{21 + 2 * (n - 1)},{22 + 2 * (n - 1)}"
        cmd = [sys.executable, "-W", "ignore", os.path.join(HERE, "harness.py"), "skill", kind, CATALOGUE[kind], "--tries", str(a.tries),
               "--picks", str(a.picks), "--seeds", seeds, "--field", fdir.replace("~/", ""), "--off", str(a.off)]
        if prev:
            cmd += ["--control", prev, "--base", f"{VERRA}/skills/{prev}.c"]
        t0 = time.time()
        p = subprocess.run(cmd, capture_output=True, text=True, cwd=HERE)
        open(os.path.join(HERE, f"harness_{kind}_r{n}.log"), "w").write(p.stdout + "\n--- stderr\n" + p.stderr)
        m = re.search(r'\{\s*"job".*\}', p.stdout, re.S)
        if p.returncode != 0 or not m:
            # the harness itself failed (the agent never ran): that is not a round - stop loudly, record nothing
            log(kind, f"round {n} HARNESS ERROR (rc {p.returncode}), round not recorded: {p.stderr.strip().splitlines()[-1] if p.stderr.strip() else 'no result'}")
            sys.exit(2)
        res = json.loads(m.group(0))
        job = res.get("job", "")
        if job:   # keep the job's evidence with the round
            ssh(f"cp -r ~/{VERRA}/agent/jobs/{job} ~/{VERRA}/{rd}/job 2>/dev/null")
        passed = bool(res.get("passed")) and bool(res.get("deployed"))
        if passed:
            prev = res["name"]; misses = 0
            ssh(f"cp ~/{VERRA}/skills/{prev}.c ~/{VERRA}/{rd}/skill.c")
            h = heldout(kind, prev, rd, a.off)
        else:
            misses += 1
            if prev: ssh(f"cp ~/{VERRA}/skills/{prev}.c ~/{VERRA}/{rd}/skill_unchanged.c")
            # same program as round n-1: same numbers (not re-run)
            h = {k: rounds[-1][k] for k in ("done", "done_lo", "done_hi", "first_try", "tries_per_line", "exceptions")}
            ssh(f"echo 'no update this round: program {prev or 'builtin'} unchanged; held-out numbers carried from round {n - 1}' > ~/{VERRA}/{rd}/heldout.txt")
        rounds.append(dict(round=n, program=prev or "builtin", gate="pass" if passed else ("fail" if res.get("gate_runs") else "none"),
                           **{k: h[k] for k in ("done", "done_lo", "done_hi", "first_try", "tries_per_line", "exceptions")},
                           agent_s=res.get("seconds", round(time.time() - t0)), gate_runs=res.get("gate_runs", 0),
                           loc=res.get("lines", 0) if passed else 0, job=job))
        log(kind, f"round {n} gate {rounds[-1]['gate']} program {rounds[-1]['program']} held-out done {h['done']:.3f} "
                  f"tries {h['tries_per_line']:.2f} exc {h['exceptions']} agent {rounds[-1]['agent_s']} s gate runs {rounds[-1]['gate_runs']}")
        save()
        if misses >= 2:
            log(kind, f"stop: {misses} rounds in a row without a gate pass"); break
    log(kind, "done")

if __name__ == "__main__":
    main()
