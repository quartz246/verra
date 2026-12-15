#!/usr/bin/env python3
"""ops.py - the floor's ops agents: an incident on the floor becomes a case, and agents close it.

  ops.py watch                       follow the hub's live stream; open a case when the cell rolls a pick program back,
                                     or when items of one kind keep landing on the problem shelf
  ops.py case <kind> <skill> [--cell N] [--evidence file]     open one case by hand (same path as watch)

One case, start to finish (every step is a telemetry line, src "agent", k "case", so the page can show it live):
  opened    the cell's own record of the incident (strikes, rollback) is collected into INCIDENT.md
  writing   the engineer agent (an AI agent CLI) gets the faulty program, the record and one command, ./gate
  gate      the gate builds the fix and runs it in the simulator against the built-in picker (pass = clear win, on time)
  review    a second, independent agent reads the incident, the old and the new program and the gate result; it can veto
  deploy    only a fix that passed the gate AND the review is built for QNX and switched on (brain command "skill")
  verify    the live floor is watched: the fix must answer N times with no strike; then the case is closed
The agents cannot deploy; this script does, and only on gate pass + review approve. QNX still fences the new program.
Runs on the workstation under the owner's CLI login (like harness.py); build, simulator and floor are on the simulation host.
"""
import argparse, hashlib, json, os, re, subprocess, sys, time, urllib.request
import harness as H
AGENT_MODEL = os.environ.get("AGENT_MODEL", "")   # the agent model, set where it runs

HUB_HTTP = os.environ.get("VERRA_HUB_HTTP", "http://127.0.0.1:9600")
LOCAL = os.environ.get("VERRA_LOCAL", "")     # a local copy of the verra tree (cell built for Linux, world): gates and field reports run here,
TOOLS = os.environ.get("VERRA_TOOLS", "1") == "1"      # engineer agents may design a third tool (cell tool3)
                                              # not on the simulation host, so they never take cores from the real-time QNX floor
CATALOGUE = {
    "wiring_harness": "Wiring harness (bagged): a coiled cable harness sealed in a soft plastic pouch, about 260 x 70 x 30 mm. "
                      "Pouches lie flat or tilted, a few in a tote, sometimes overlapping.",
    "shaft": "Gear shaft: a solid steel cylinder, 44 mm in diameter and 250 mm long, 0.95 kg. Shafts lie on their side, "
             "loose, 4 to 6 in a tote, sometimes touching or crossing each other.",
}
def catalogue(kind):
    """the supplier's line for a kind: agent/catalogue.json on the simulation host (qnx3), else the built-in few"""
    try: return json.loads(H.ssh(f"cat ~/{H.VERRA}/agent/catalogue.json").stdout)[kind]
    except Exception: return CATALOGUE.get(kind, kind.replace("_", " "))

TOOLTEXT = """
## You may also design a tool
The arm has two tools today (see `verra_skill.h`). You may design ONE tool of your own; it hangs in tool rack slot 3.
Describe it in a file `tool.json` next to `skill.c`:

    {"name": "...", "family": "suction" | "fingers" | "magnet", ...numbers..., "mass_kg": 0.05-1.5}

- suction: "cups" 1 or 2, "cup_d_mm" 20-60, "bellows_mm" 5-25, and for 2 cups "spacing_mm" 40-150 (centre to centre
  along the attempt's yaw; at least cup_d_mm + 5).
- fingers: "finger_len_mm" 40-160, "max_open_mm" 30-180, "pad_w_mm" 10-40, "grip_n" 10-80.
- magnet: "face_w_mm" 20-120, "face_l_mm" 20-200 (long side along yaw), "pull_n" 50-600.

The cell refuses any number outside these ranges and says why (the gate then stops with `TOOL REFUSED`; that run is used).
To use your tool set `out->a[i].tool = VS_TOOL3`. x, y, z, yaw (and open, for a fingers tool) mean the same as for the
built-in tool of that family: suction and magnet come straight down to z, fingers close along yaw with tips at z.
Read your tool's numbers in the plan function from `f->tool3` (a `const vs_tool3_t *`: family, cups, cup_d, spacing,
bellows, finger_len, max_open, pad_w, grip_n, face_w, face_l, pull_n, in metres and newtons; NULL if your tool was
refused or you have none). If it is NULL, plan with the built-in tools.
The tool is judged by a SIMULATED model: a wider cup holds more weight and lever but must seal over a larger patch;
two cups each need their own seal; longer or wider fingers reach and fit differently; a magnet holds only solid steel
goods (not bags of parts), its pull falls fast with any air gap and with less flat contact (a round bar gives a thin
contact line), and it can lift a touching steel neighbour too, which is a miss. Changing to your tool costs a tool
change like the others. A tool is optional: design one only if the failures point at the tool and not at where the
arm grabs. If you do, say in your reply what in the evidence made you choose its family and sizes.
`ANALYST_TOOLS.md` (if present) is the analyst agent's reading of a whole shift's misses and its tool proposals; it is
a colleague's opinion from counts, not a test result.
"""
SHELF = """\
# Your job: get items off the problem shelf

You are the engineer on call for a robot picking cell. Items of the kind below keep ending on the problem shelf:
the arm tried every step of its built-in routine and could not pick them. `INCIDENT.md` is the cell's own record of
the latest failures on the live floor; `field/` holds camera frames and every grasp attempt on this kind
(read `field/README.md`).{base}
Write ONE C file, `skill.c`, implementing

    int skill_plan(const vr_frame_t *f, const vr_cand_t *cands, int ncand, vr_plan_t *out);

exactly as described in `verra_skill.h` (read its top comment first: it is the whole contract, including what each
tool can physically hold). `example_hose_coil_v1.c` is a working program for a different item.

## The item
{catalogue}

## What you have
- `INCIDENT.md`, `field/`   what the cell saw and tried. No one tells the cell why a grasp failed; work it out.
- `verra_skill.h`, `example_hose_coil_v1.c`
- `./gate`            your only build-and-test command. It builds `skill.c`, runs it in the simulator against
                      {vs} on the same totes and prints `VERDICT pass|fail: reason`. About a minute per run.
                      You have at most {tries} runs.
{tool}{note}
## Rules
- Only `skill.c` (and `tool.json` if you design a tool). Include the header as `#include "verra_skill.h"`. No includes beyond it, `<math.h>`, `<string.h>`,
  `<stdint.h>`. No I/O, no malloc, no clocks, no globals that persist. Under about 150 lines.
- 50 ms per call on a busy machine: a small, bounded amount of work for any tote content.
- You pass when your program is a clear win over {vs} and the cell dropped none of its answers.
- If the item cannot physically be held by either tool, say so plainly instead of forcing a pass.
- Run the gate as exactly `./gate` (no pipes, no redirection, nothing before or after it); any other command is refused.
- Stop at the first `VERDICT pass`. Then reply with three lines: why the items failed, what your program does, the numbers. Then two more lines for the operator's screen, each one plain sentence of at most 22 words, no numbers in brackets, no code names: `CAUSE: <why the pick failed, physically>` and `FIX: <what the new program does differently>`.
"""
ENGINEER = """\
# Your job: repair a pick program that the robot cell switched off

You are the engineer on call for a robot picking cell. The cell was running `current_skill.c` for the item below.
It broke the cell's rules three times in a row, so the cell unloaded it and went back to its built-in chooser.
`INCIDENT.md` is the cell's own record of what happened. Find the fault, fix it, and keep what the program did right.
Write the repaired program as ONE C file, `skill.c`, implementing

    int skill_plan(const vr_frame_t *f, const vr_cand_t *cands, int ncand, vr_plan_t *out);

exactly as described in `verra_skill.h` (read its top comment first: it is the whole contract).

## The item
{catalogue}

## What you have
- `INCIDENT.md`       what the cell recorded: which rule was broken, when, on which totes.
- `current_skill.c`   the program that was switched off.
- `verra_skill.h`     the interface, the limits, the helper functions you may call (vs_*).
- `example_hose_coil_v1.c`   a skill that passed the gate for a different item.
- `./gate`            your only build-and-test command. It builds `skill.c`, runs it in the simulator against the
                      built-in chooser on the same totes and prints `VERDICT pass|fail: reason`. About a minute per run.
                      You have at most {tries} runs.
{note}
## Rules
- Only `skill.c`. Include the header as `#include "verra_skill.h"`. No includes beyond it, `<math.h>`, `<string.h>`,
  `<stdint.h>`. No I/O, no malloc, no clocks, no globals that persist. Under about 150 lines.
- The cell gives your program 50 ms per call on a busy machine; answer in a small, bounded amount of work for ANY tote
  content (the incident may be exactly this). Late or out-of-range answers are thrown away.
- You pass when the repaired program is a clear win over the built-in chooser and the cell dropped none of its answers.
- Run the gate as exactly `./gate` (no pipes, no redirection, nothing before or after it); any other command is refused.
- Stop at the first `VERDICT pass`. Then reply with three lines: what the fault was, what you changed, the numbers. Then two more lines for the operator's screen, each one plain sentence of at most 22 words, no numbers in brackets, no code names: `CAUSE: <why the pick failed, physically>` and `FIX: <what the new program does differently>`.
"""
REVIEWER = """\
# Your job: review a repair before it goes onto a live robot floor

Another engineer repaired a pick program that the robot cell had switched off. You are the independent reviewer.
You did not write it. If you approve, it is built and switched on for real arms; if you veto, it is not.

Read, in this order: `INCIDENT.md` (the cell's record of the fault), `old_skill.c` (the program that was switched off),
`new_skill.c` (the repair), `gate.json` (the simulator result of the repair against the built-in chooser),
`engineer_note.txt` (what the engineer says they did), and `verra_skill.h` (the contract; read its top comment).

Check, and say what you found for each:
1. Is the fault in INCIDENT.md really gone, for ANY tote content, not just the gate's totes? (e.g. every loop bounded,
   no work that grows with the square of the number of items, no waiting, no clocks)
2. Does `new_skill.c` keep to the contract: only the allowed includes, no I/O, no malloc, no persistent globals,
   every index in range, every value it returns inside the limits in the header?
3. Does the gate result support deploying it (lines planned, answers dropped, done rate, tries per line)?
4. Anything else that could hurt a real arm or stall the cell.

5. If `new_tool.json` is there, the engineer also designed a tool for rack slot 3 (ranges and the simulated tool model
   are described in the header). Do its family and sizes make physical sense for this item, does the program still work
   when `f->tool3` is NULL, and does the gate result, not the engineer's story, show the tool earning its place?

You can only read. End your reply with exactly one line:
`REVIEW approve: <one sentence>`   or   `REVIEW veto: <one sentence the engineer can act on>`
"""

def case_tele(case, stage, **kw):
    d = H.tele("case", case=case, stage=stage, **kw); print(time.strftime("%H:%M:%S"), case, stage, json.dumps(kw)[:300], flush=True); return d

SAY = {"case": "", "role": "", "last": 0.0}
def say(ev):
    """forward what the agent does as short telemetry lines (src agent, k say): its words, the files it reads, its gate runs"""
    if ev.get("type") != "assistant" or not SAY["case"]: return
    for c in (ev.get("message") or {}).get("content") or []:
        text = None
        if c.get("type") == "text" and c.get("text", "").strip(): text = c["text"].strip()
        elif c.get("type") == "tool_use":
            i = c.get("input") or {}; n = c.get("name")
            text = {"Read": "reads " + os.path.basename(str(i.get("file_path", ""))), "Write": "writes " + os.path.basename(str(i.get("file_path", ""))),
                    "Edit": "edits " + os.path.basename(str(i.get("file_path", ""))), "Bash": "runs " + str(i.get("command", ""))[:60],
                    "Grep": "searches for " + str(i.get("pattern", ""))[:60], "Glob": "lists " + str(i.get("pattern", ""))[:60]}.get(n, str(n))
            text = "[" + text + "]"
            try:                                           # the file as the agent just wrote it, for the page (stage "draft")
                fn = os.path.basename(str(i.get("file_path", "")))
                if n == "Write" and fn in ("skill.c", "tool.json") and i.get("content"):
                    body = str(i["content"]); parts = [body[k:k + 800] for k in range(0, len(body), 800)][:10]
                    for k, p in enumerate(parts): H.tele("case", case=SAY["case"], stage="draft", file=fn, text=p, part=k + 1, parts=len(parts), lines=body.count("\n"))
                elif n == "Edit" and fn in ("skill.c", "tool.json") and i.get("new_string"):
                    H.tele("case", case=SAY["case"], stage="draft", file=fn, text=str(i["new_string"])[:800], part=1, parts=1, edit=True)
            except Exception: pass
        if text: H.tele("say", case=SAY["case"], role=SAY["role"], text=text[:600])

def case_text(case, stage, text, **kw):
    """a long text as several telemetry lines (each under the datagram limit): part i of n, same stage"""
    text = text or ""; parts = [text[i:i + 850] for i in range(0, max(len(text), 1), 850)][:8]
    for i, p in enumerate(parts): case_tele(case, stage, text=p, part=i + 1, parts=len(parts), **kw)

def claude(prompt, cwd, tools, allowed, log):
    cmd = ["claude", "-p", prompt, *(["--model", AGENT_MODEL] if AGENT_MODEL else []), "--output-format", "stream-json", "--verbose",
           "--permission-mode", "acceptEdits", "--tools", tools, "--allowedTools", *allowed,
           "--disallowedTools", "Agent", "WebFetch", "WebSearch", "--setting-sources", "", "--strict-mcp-config"]
    p = subprocess.Popen(cmd, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True); final = ""
    with open(log, "a") as lf:
        for line in p.stdout:
            lf.write(line); lf.flush()
            try: ev = json.loads(line)
            except ValueError: continue
            if ev.get("type") == "result": final = ev.get("result", "")
            try: say(ev)
            except Exception: pass
            yield None
    p.wait(); yield final

def case_facts(case, text):
    """the engineer's one-sentence cause and fix, as their own fields for the case screen (stage "facts")"""
    import re
    f = {k.lower(): m.group(1).strip().strip("`*")[:220] for k in ("CAUSE", "FIX") for m in [re.search(r"(?mi)^[\s>*`-]*%s:\s*(.+)$" % k, text or "")] if m}
    if f: case_tele(case, "facts", **f)

def run_claude(*a):
    final = ""
    for x in claude(*a):
        if x is not None: final = x
    return final

def stream():
    """raw telemetry lines of the live run as dicts (tail of the hub's recording on the simulation host). The hub starts a new run
    folder when it restarts, so the tail is restarted whenever runs/current points somewhere new."""
    pat = '"k":"(skill|skus|exception|pick|trace|vision|adapt|retry|start|reset)"'
    sh = (f"cd ~/{H.VERRA}/runs; cur=$(readlink current); tail -n 0 -F $cur/telemetry.jsonl 2>/dev/null | grep --line-buffered -E '{pat}' & "
          "while [ \"$(readlink current)\" = \"$cur\" ]; do sleep 3; done; kill %1; echo '{\"k\":\"_newrun\"}'")
    while True:
        p = subprocess.Popen(["ssh", H.FLEET, sh], stdout=subprocess.PIPE, text=True, errors="replace")
        try:
            for line in p.stdout:
                try: m = json.loads(line)
                except ValueError: continue
                if isinstance(m, dict):
                    if m.get("k") == "_newrun": break
                    yield m
        finally:
            p.kill()
        time.sleep(1)

def send_brain(body):
    """a command straight to the brain's command port on the simulation host (UDP 127.0.0.1:9611)"""
    import shlex
    py = "import socket,sys; socket.socket(socket.AF_INET,socket.SOCK_DGRAM).sendto(sys.argv[1].encode(),('127.0.0.1',9611))"
    H.ssh("python3 -c " + shlex.quote(py) + " " + shlex.quote(json.dumps(body)))

ARM_OF = {}                                                # shelved tote -> the arm that failed on it

def send_cmd(body):
    """operator command through the hub, sent from the simulation host itself (the hub takes operator commands only from its own host)"""
    import shlex
    r = H.ssh("curl -s -m 10 -X POST -H 'Content-Type: application/json' -d " + shlex.quote(json.dumps(body)) + " http://127.0.0.1:9600/api/cmd")
    return (r.stdout or r.stderr or "")[:200]

def run_case(kind, skill, cell=None, evidence=None, tries=5, picks=150, seeds="21,22", verify_n=15, off=60, deploy=True, mode="repair", shelved=(), name=None, base_src=None):
    case = time.strftime("%H%M%S") + "-" + (skill if mode == "repair" else kind); t0 = time.time()
    box = os.path.join(H.HERE, "cases", time.strftime("%Y%m%d-") + case); os.makedirs(box)
    job = "case-" + time.strftime("%Y%m%d-") + case
    v = 1
    if not name:
        taken = H.ssh(f"ls ~/{H.VERRA}/skills/ 2>/dev/null").stdout.split()
        while f"{kind}_v{v}.c" in taken: v += 1
        name = f"{kind}_v{v}"
    H.ssh(f"mkdir -p ~/{H.VERRA}/agent/work/{job}")
    for src, dst in ((f"common/verra_skill.h", "verra_skill.h"), ("cell/skills/hose_coil_v1.c", "example_hose_coil_v1.c")):
        subprocess.run(["scp", "-q", f"{H.FLEET}:{H.VERRA}/{src}", os.path.join(box, dst)], check=True)
    if base_src:                                             # the program in use is a local file (learning loop)
        where = base_src; open(os.path.join(box, "current_skill.c"), "wb").write(open(base_src, "rb").read())
    else:
        where = H.ssh(f"cd ~/{H.VERRA} && ls skills/{skill}.c cell/skills/{skill}.c skills/planted/{skill}.c 2>/dev/null | head -1").stdout.strip()
        if not where and mode == "repair": case_tele(case, "failed", why=f"no source for {skill}"); return
        if where: subprocess.run(["scp", "-q", f"{H.FLEET}:{H.VERRA}/{where}", os.path.join(box, "current_skill.c")], check=True)
    control = skill if (mode == "shelf" and where) else ""
    if mode == "shelf":                                      # field data: what the cell sees and tries on this kind (simulator, no truth)
        fd = f"~/{H.VERRA}/cell/field/case_{kind}_{case}"
        if LOCAL and (not where or base_src):
            lf = os.path.join(LOCAL, "cell", "field", f"case_{kind}_{case}")
            subprocess.run(f"cd {LOCAL}/cell && VERRA_ROOT={LOCAL} OFF={off} {'SKILL=' + skill if base_src else ''} nice -n 10 timeout 600 flock /tmp/verra_gate.lock bash tools/kind_report.sh {kind} 40 {int(time.time()) % 400 + 500} {lf} >/dev/null 2>&1", shell=True)
            subprocess.run(["cp", "-r", lf, os.path.join(box, "field")])
        else:
            H.ssh(f"cd ~/{H.VERRA}/cell && OFF={off} {'SKILL=' + skill if where else ''} nice -n 10 timeout 600 bash tools/kind_report.sh {kind} 40 {int(time.time()) % 900 + 400} {fd} >/dev/null 2>&1")
            subprocess.run(["scp", "-qr", f"{H.FLEET}:{fd[2:]}", os.path.join(box, "field")])
    ev = evidence or [f"(no event lines were captured; the cell reported that {skill} was switched off after three strikes)"]
    try:                                                     # what the engineer is looking at, for the case screen: camera frames of the failed tries
        import re as _re
        fr = list(dict.fromkeys(_re.findall(r'"frame":\s*"([^"]+)"', "\n".join(ev))))[-8:]
        why = list(dict.fromkeys(_re.findall(r'"why":\s*"([^"]{4,90})"', "\n".join(ev))))[-4:]
        run = H.ssh(f"readlink ~/{H.VERRA}/runs/current").stdout.strip()
        case_tele(case, "evidence", run=run, frames=fr, causes=why, totes=[int(x) for x in list(shelved)[:6]], cell=cell, lines=len(ev))
    except Exception as e: print("evidence stage:", repr(e)[:200], flush=True)
    open(os.path.join(box, "INCIDENT.md"), "w").write(
        (f"# Incident: pick program `{skill}` switched off by the cell" if mode == "repair" else f"# Incident: {kind} items on the problem shelf ({len(shelved)} totes now)") + f"\n\nItem kind: {kind}" + (f"   Arm: {cell}" if cell is not None else "") +
        "\n\nThe cell's own event lines, oldest first (\"why\" is the cell's reason in words; ms values are measured):\n\n" +
        "\n".join("    " + e for e in ev[-40:]) + ("" if mode == "repair" else "\n\nThe arm's routine: best suction point, second point, change to fingers, nudge and retry; after that the tote goes to the problem shelf.\n") + "\n\nRule: a pick program must answer within 50 ms. A late, crashed or out-of-range answer is a strike; "
        "the built-in chooser picks that item instead. Three strikes in a row and the program is unloaded.\n")
    try: w0 = json.loads(ev[0] if mode == "shelf" else ev[-1]); why = {k: w0[k] for k in ("k", "ev", "kind", "reason", "picks", "window", "exceptions", "layer_mean", "s_per_line", "s_per_line_all", "tries", "tool", "skill", "strikes", "why") if k in w0}
    except Exception: why = {"text": (ev[-1][:160] if ev else "")}
    case_tele(case, "opened", mode=mode, kind=kind, skill=skill, cell=cell, shelved=len(shelved), why=why, events=len(ev))
    if TOOLS and mode == "shelf" and os.path.exists(os.path.join(H.HERE, "tools_report.md")):
        open(os.path.join(box, "ANALYST_TOOLS.md"), "w").write(open(os.path.join(H.HERE, "tools_report.md")).read())
    gate = os.path.join(box, "gate")
    gs = H.GATE.format(tries=tries, fleet=H.FLEET, verra=H.VERRA, job=job, name=name, kind=kind, picks=picks, seeds=seeds, control=control, off=off)
    if LOCAL and (not control or base_src):                # run the gate on the local kit (same cell code and world), one at a time
        out = []
        for ln in gs.splitlines():
            if ln.startswith("scp -q .send.c"): ln = f"mkdir -p {LOCAL}/agent/work/{job} && cp .send.c {LOCAL}/agent/work/{job}/{name}.c"
            elif ln.startswith("if [ -f tool.json ]; then scp"): ln = f"rm -f {LOCAL}/agent/work/{job}/{name}.tool.json; [ -f tool.json ] && cp tool.json {LOCAL}/agent/work/{job}/{name}.tool.json"
            elif ln.startswith("OUT=$(ssh "): ln = (f"OUT=$(cd {LOCAL}/cell && VERRA_ROOT={LOCAL} CONTROL_SKILL={control} OFF={off} nice -n 10 timeout 600 flock /tmp/verra_gate.lock "
                                                    f"bash tools/skill_gate.sh ../agent/work/{job}/{name}.c {kind} {picks} {seeds} 2>&1 | tail -60)")
            out.append(ln)
        gs = "\n".join(out) + "\n"
    open(gate, "w").write(gs)
    os.chmod(gate, 0o755)
    note = ""; approved = False; passed = None; review = ""
    for attempt in (1, 2):                                   # second attempt only after a reviewer veto
        if mode == "repair": task = ENGINEER.format(catalogue=catalogue(kind), tries=tries, note=note)
        else: task = SHELF.format(catalogue=catalogue(kind), tries=tries, note=note, vs=("the program in use now (`current_skill.c`)" if control else "the built-in chooser"), tool=(TOOLTEXT if TOOLS else ""),
                                  base=("\n`current_skill.c` is the program the cell runs for this item now; start from it." if control else ""))
        open(os.path.join(box, "TASK.md"), "w").write(task)
        case_tele(case, "writing", attempt=attempt, model=AGENT_MODEL or "default"); SAY.update(case=case, role="engineer")
        seen = set(); final = ""
        for x in claude("Read TASK.md and do the job it describes.", box, "Read,Write,Edit,Bash,Grep,Glob",
                        ["Bash(./gate)", "Bash(./gate:*)", "Bash(bash ./gate)", "Read", "Write", "Edit", "Grep", "Glob"], os.path.join(box, "engineer.jsonl")):
            if x is not None: final = x
            for n in range(1, tries + 1):
                f = os.path.join(box, f".gate_{n}.json")
                if n not in seen and os.path.exists(f):
                    try: g = json.load(open(f))
                    except ValueError: continue
                    if "pass" not in g: continue
                    seen.add(n); case_tele(case, "gate", **{"try": n, "pass": g["pass"]}, why=g["why"][:200])
        gates = [json.load(open(os.path.join(box, f".gate_{n}.json"))) for n in sorted(seen)]
        ok = [g for g in gates if g.get("pass")]
        if not ok:
            case_text(case, "analysis", final, role="engineer"); case_facts(case, final)
            case_tele(case, "failed", why="no gate pass in %d runs" % len(gates), seconds=round(time.time() - t0)); break
        passed = ok[-1]; n = passed["try"]
        rb = os.path.join(box, f"review_{attempt}"); os.makedirs(rb)
        for src, dst in (("INCIDENT.md", "INCIDENT.md"), ("current_skill.c" if where else "example_hose_coil_v1.c", "old_skill.c"), (f".try_{n}.c", "new_skill.c"),
                         (f".gate_{n}.json", "gate.json"), ("verra_skill.h", "verra_skill.h")):
            open(os.path.join(rb, dst), "wb").write(open(os.path.join(box, src), "rb").read())
        tj = os.path.join(box, f".try_{n}.tool.json"); tool = None
        if os.path.exists(tj):
            open(os.path.join(rb, "new_tool.json"), "wb").write(open(tj, "rb").read())
            try: tool = json.load(open(tj)); case_tele(case, "tool", tool=tool, **{"try": n})
            except Exception: tool = None
        open(os.path.join(rb, "engineer_note.txt"), "w").write(final); open(os.path.join(rb, "REVIEW.md"), "w").write(REVIEWER)
        case_text(case, "analysis", final, role="engineer"); case_facts(case, final)
        case_tele(case, "review", attempt=attempt, state="reading"); SAY.update(case=case, role="reviewer")
        review = run_claude("Read REVIEW.md and do the review it describes.", rb, "Read,Grep,Glob", ["Read", "Grep", "Glob"], os.path.join(box, "reviewer.jsonl"))
        m = re.findall(r"REVIEW (approve|veto): (.+)", review or "")
        verdict, why = (m[-1] if m else ("veto", "the reviewer gave no verdict line"))
        open(os.path.join(rb, "review.txt"), "w").write(review or "")
        case_text(case, "review_text", review, attempt=attempt)
        approved = verdict == "approve"
        case_tele(case, "review", attempt=attempt, state=verdict, why=why[:220])
        if approved: break
        note = ("\n## A reviewer vetoed your last repair\nTheir reason: " + why + "\nYour last program is still in `skill.c`. Fix that and pass the gate again.\n")
        tries_left = tries - len(seen)
        if tries_left < 1: case_tele(case, "failed", why="reviewer veto and no gate runs left"); break
    res = dict(case=case, kind=kind, skill=skill, name=name, passed=bool(passed), approved=approved, seconds=round(time.time() - t0), box=box,
               src=(os.path.join(box, f".try_{passed['try']}.c") if passed else None), gate=(passed or {}).get("why", ""), review=(review or "")[-400:])
    if passed and approved and deploy:
        code = open(os.path.join(box, f".try_{passed['try']}.c"), "rb").read()
        code = re.sub(rb'"([./]*common/)?verra_skill\.h"', b'"../common/verra_skill.h"', code); sha = hashlib.sha256(code).hexdigest()
        dep = os.path.join(box, name + ".c"); open(dep, "wb").write(code)
        subprocess.run(["scp", "-q", dep, f"{H.FLEET}:{H.VERRA}/skills/{name}.c"], check=True)
        tj = os.path.join(box, f".try_{passed['try']}.tool.json")
        if os.path.exists(tj): subprocess.run(["scp", "-q", tj, f"{H.FLEET}:{H.VERRA}/skills/{name}.tool.json"], check=True)
        else: H.ssh(f"rm -f ~/{H.VERRA}/skills/{name}.tool.json")
        r = H.ssh(f"cd ~/{H.VERRA}/cell && make -s skill SKILL=$HOME/{H.VERRA}/skills/{name}.c && "
                  f"bash -c 'source ~/qnx800/qnxsdp-env.sh >/dev/null 2>&1; make -s skill SKILL=$HOME/{H.VERRA}/skills/{name}.c TARGET=qnx' && echo BUILT")
        built = "BUILT" in r.stdout
        if built:                                            # put the QNX binary into the running guest and start its runner (qnx3's tool); no READY, no switch
            rd = H.ssh(f"bash ~/{H.VERRA}/cell/tools/deploy_skill_qnx.sh {name} 2>&1 | tail -3")
            built = "READY" in rd.stdout
            if not built: case_tele(case, "failed", why=("the program was built but its QNX process did not start on the floor: " + rd.stdout.strip()[-160:]))
        H.tele("deploy", job=job, case=case, kind=kind, skill=kind, version=v, name=name, sha256=sha, lines=code.count(b"\n"), built_qnx=built)
        sent = send_cmd({"cmd": "skill", "kind": kind, "name": name, "by": "operator", "via": "ops-agent", "case": case}) if built else "not built"
        case_tele(case, "deploy", name=name, lines=code.count(b"\n"), built_qnx=built, replaces=skill, cmd=sent[:120])
        res.update(deployed=built, sha256=sha)
        if built and mode == "shelf" and shelved:
            want = set(shelved); done = {}; tv = time.time()
            for t in shelved:                                   # back to the same arm that could not pick it
                body = {"cmd": "retry", "tote": t, "by": "operator", "via": "ops-agent", "case": case}
                if ARM_OF.get(t) is not None: body["arm"] = ARM_OF[t]
                send_brain(body)                              # the hub does not pass "retry"; it goes to the brain's own command port
            case_tele(case, "verify", need=len(want), state=f"sent {len(want)} shelved totes back to the arm that could not pick them", totes=sorted(want), arms=[ARM_OF.get(t) for t in sorted(want)])
            for m in stream():
                if m.get("src") == "cell" and m.get("k") == "pick" and m.get("tote") in want and m.get("skill") == name:
                    done[m["tote"]] = bool(m.get("ok"))
                    case_tele(case, "retry", tote=m["tote"], arm=m.get("cell"), ok=bool(m.get("ok")), tries=m.get("tries"), tool=m.get("tool"), program=name)
                if len(done) == len(want) or time.time() - tv > 900: break
            solved = sum(done.values())
            case_tele(case, "closed" if solved else "failed", solved=solved, of=len(want), picked=solved, totes=len(want), program=name, seconds=round(time.time() - t0),
                      why=f"{solved} of {len(want)} shelved totes picked by {name}; {len(want) - len(done)} not retried within 15 min")
            res.update(verified=bool(solved), solved=solved, of=len(want))
        elif built and verify_n:
            answers = strikes = 0; tv = time.time(); case_tele(case, "verify", need=verify_n, state="watching the floor")
            for m in stream():
                if m.get("src") == "cell" and m.get("k") == "skill" and m.get("skill") == name:
                    if m.get("ev") == "plan": answers += 1
                    elif m.get("ev") in ("strike", "rollback"): strikes += 1
                if answers >= verify_n or strikes or time.time() - tv > 900: break
            good = answers >= verify_n and not strikes
            case_tele(case, "closed" if good else "failed", answers=answers, strikes=strikes, seconds=round(time.time() - t0),
                      why=(f"{name} answered {answers} times on the floor with no strike" if good else f"{answers} answers, {strikes} strikes in {round(time.time() - tv)} s"))
            res.update(verified=good, answers=answers, strikes=strikes)
    res["seconds"] = round(time.time() - t0)
    json.dump(res, open(os.path.join(box, "result.json"), "w"), indent=1)
    subprocess.run(["rsync", "-a", box + "/", f"{H.FLEET}:{H.VERRA}/agent/cases/{os.path.basename(box)}/"])
    print(json.dumps(res, indent=1)); return res

def watch(a):
    kinds = {}; recent = {}; busy = set(); sku_kind = {}; cur = {}; shelf = {}; last_case = {}; hour = []
    H.tele("case", case="watch", stage="on_duty", text="ops agents on duty: watching every arm for switched-off programs, problem-shelf items and slow or failing item kinds")
    print("ops watch on", HUB_HTTP, flush=True)
    for m in stream():
        if m.get("src") == "brain" and m.get("k") == "skill" and m.get("kind"): kinds[m.get("name") or ""] = m.get("kind"); cur[m["kind"]] = m.get("name") or "builtin"
        if m.get("src") == "world" and m.get("k") == "skus":
            for x in m.get("skus", []): sku_kind[x["sku"]] = x["kind"]
        if m.get("src") == "cell" and m.get("k") in ("trace", "vision", "pick") and m.get("task") is not None:      # rolling record per task, for the incident file
            recent.setdefault(("task", m["task"]), []).append(json.dumps({k: m[k] for k in m if k not in ("rx", "t")})[:400])
            if len(recent) > 4000: recent.pop(next(iter(recent)))
        only = set(x for x in a.only.split(",") if x)
        if only and (m.get("kind") or sku_kind.get(m.get("sku"))) not in only and m.get("k") in ("adapt", "exception", "pick"): continue
        if not a.no_adapt and m.get("src") == "brain" and m.get("k") == "adapt" and m.get("kind") and m.get("reason") in ("failing", "slow"):
            kind = m["kind"]; now = time.time(); hour[:] = [x for x in hour if now - x < 3600]
            if now - last_case.get(kind, 0) > a.cooldown and len(hour) < a.max_per_hour:
                last_case[kind] = now; hour.append(now)
                ev = [json.dumps({k: m[k] for k in m if k not in ("rx", "t")})] + shelf.get(kind, {}).get("ev", [])[-30:]
                run_case(kind, cur.get(kind, "builtin"), evidence=ev, tries=a.tries, off=a.off, mode="shelf", shelved=[t for t in shelf.get(kind, {}).get("totes", []) if t is not None][-12:])
                shelf[kind] = {"totes": [], "ev": [], "t": []}; continue
        exc = (m.get("src") == "brain" and m.get("k") == "exception") or (m.get("src") == "cell" and m.get("k") == "pick" and m.get("exception"))
        if exc:
            kind = m.get("kind") or sku_kind.get(m.get("sku"))
            if kind:
                e = shelf.setdefault(kind, {"totes": [], "ev": [], "t": []}); now = time.time()
                if m.get("tote") not in e["totes"]: e["totes"].append(m.get("tote"))
                if m.get("tote") is not None and (m.get("cell") is not None or m.get("arm") is not None): ARM_OF[m["tote"]] = m.get("cell") if m.get("cell") is not None else m.get("arm")
                e["ev"] += recent.get(("task", m.get("task")), [])[-12:]; e["t"] = [x for x in e["t"] if now - x < a.window] + [now]
                hour[:] = [x for x in hour if now - x < 3600]
                if len(e["t"]) >= a.min_exceptions and now - last_case.get(kind, 0) > a.cooldown and len(hour) < a.max_per_hour:
                    last_case[kind] = now; hour.append(now); totes = [t for t in e["totes"] if t is not None][-12:]
                    run_case(kind, cur.get(kind, "builtin"), cell=m.get("cell"), evidence=e["ev"][-40:], tries=a.tries, off=a.off, mode="shelf", shelved=totes)
                    shelf[kind] = {"totes": [], "ev": [], "t": []}
        if m.get("src") == "cell" and m.get("k") in ("skill", "trace") and (m.get("ev") in ("strike", "rollback", "skill_strike", "skill_rollback")):
            nm = m.get("skill") or m.get("name") or (re.findall(r"skill (\w+)", m.get("why", "")) or ["?"])[0]
            recent.setdefault(nm, []).append(json.dumps({k: m[k] for k in m if k not in ("rx", "t")}))
            if m.get("k") == "skill" and m.get("ev") == "rollback" and nm not in busy:
                kind = kinds.get(nm) or a.kind
                if not kind: print("rollback of", nm, "but its item kind is unknown; pass --kind", flush=True); continue
                busy.add(nm); run_case(kind, nm, cell=m.get("cell"), evidence=recent.get(nm), tries=a.tries, off=a.off)

if __name__ == "__main__":
    ap = argparse.ArgumentParser(); ap.add_argument("what", choices=["watch", "case"]); ap.add_argument("kind", nargs="?"); ap.add_argument("skill", nargs="?")
    ap.add_argument("--cell", type=int); ap.add_argument("--evidence"); ap.add_argument("--tries", type=int, default=5); ap.add_argument("--off", type=int, default=60)
    ap.add_argument("--no-deploy", action="store_true"); ap.add_argument("--verify", type=int, default=15)
    ap.add_argument("--mode", default="repair", choices=["repair", "shelf"]); ap.add_argument("--totes", default="", help="shelved tote ids, comma separated (shelf mode)")
    ap.add_argument("--min-exceptions", type=int, default=3); ap.add_argument("--window", type=int, default=900); ap.add_argument("--cooldown", type=int, default=1800); ap.add_argument("--max-per-hour", type=int, default=6); ap.add_argument("--only", default="", help="open cases only for these kinds (comma separated)"); ap.add_argument("--no-adapt", action="store_true", help="open cases only on problem-shelf items and switched-off programs, not on slow/failing flags")
    a = ap.parse_args()
    if a.what == "watch": watch(a)
    else: run_case(a.kind, a.skill, cell=a.cell, evidence=(open(a.evidence).read().splitlines() if a.evidence else None), tries=a.tries, off=a.off, deploy=not a.no_deploy, verify_n=a.verify, mode=a.mode, shelved=[int(x) for x in a.totes.split(',') if x])
