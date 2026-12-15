#!/usr/bin/env python3
"""analyst.py - the floor's analyst agent: every few minutes it reads the live floor's last minutes of picks and failures
and writes a short findings report (an AI agent CLI, read-only, no tools). Telemetry: src agent, k case, case "analyst",
stage "report" {text}; k say role "analyst". It only reports; cases are opened by ops.py."""
import json, subprocess, sys, time
import harness as H

STATS = r'''
import json,collections,os,sys
AGENT_MODEL = os.environ.get("AGENT_MODEL", "")   # the agent model, set where it runs
R=((os.environ.get("VERRA_ROOT") or os.path.dirname(os.path.dirname(os.path.abspath(__file__)))) + "/runs/current/telemetry.jsonl"); sz=os.path.getsize(R); f=open(R,"rb"); f.seek(max(0,sz-60_000_000)); f.readline()
W=float(sys.argv[1]); rows=[]; last=None; sk={}
for l in f:
    if b'"k":"pick"' not in l and b'"k":"metric"' not in l and b'"k":"skus"' not in l and b'"k":"exception"' not in l and b'"k":"error"' not in l and b'"k":"skill"' not in l: continue
    try: d=json.loads(l)
    except Exception: continue
    rows.append(d); last=d.get("rx",last)
    if d.get("k")=="skus":
        for x in d["skus"]: sk[x["sku"]]=x["kind"]
rows=[d for d in rows if last-d.get("rx",0)<W*1e9]
kind=collections.defaultdict(lambda:{"picks":0,"ok":0,"tries":0,"exc":0,"s":0.0,"fingers":0}); arm=collections.defaultdict(lambda:{"picks":0,"fail":0,"s":0.0})
errs=collections.Counter(); metric={}; skills={}
for d in rows:
    if d.get("src")=="cell" and d.get("k")=="pick":
        k=kind[sk.get(d["sku"],"sku%d"%d["sku"])]; k["picks"]+=1; k["ok"]+=bool(d["ok"]); k["tries"]+=d["tries"]; k["exc"]+=bool(d.get("exception")); k["s"]+=d["ms"]/1000; k["fingers"]+=d.get("tool")=="fingers"
        a=arm[d["cell"]]; a["picks"]+=1; a["fail"]+=not d["ok"]; a["s"]+=d["ms"]/1000
    elif d.get("k")=="metric": metric={x:d[x] for x in ("lines_done","lines_per_hour","orders_done","exceptions","queue_wait_s_p95","lease_holds","min_sep_m","collisions") if x in d}
    elif d.get("k")=="error": errs[d.get("what","?")]+=1
    elif d.get("src")=="brain" and d.get("k")=="skill": skills[d.get("kind")]=d.get("name") or "builtin"
out={"window_s":W,"kinds":{n:{"picks":v["picks"],"done_pct":round(100*v["ok"]/v["picks"]),"tries_per_pick":round(v["tries"]/v["picks"],2),"problem_shelf":v["exc"],"s_per_pick":round(v["s"]/v["picks"],1),"fingers_pct":round(100*v["fingers"]/v["picks"])} for n,v in sorted(kind.items(),key=lambda x:-x[1]["tries"]/max(1,x[1]["picks"])) if v["picks"]>=3},
     "arms":{str(c):{"picks":v["picks"],"failed":v["fail"],"s_per_pick":round(v["s"]/v["picks"],1)} for c,v in sorted(arm.items())},"floor":metric,"brain_errors":dict(errs),"programs_in_use":skills}
print(json.dumps(out))
'''
PROMPT = """You are the analyst agent on duty for a fully automated warehouse run by QNX (60 mobile robots, 8 picking arms; simulated world).
Below are measured numbers from the last {w:.0f} seconds of the live floor. Write a findings report for the operator, in plain words, at most 110 words:
- first line: one sentence on the floor's state (throughput, anything broken);
- then up to 4 short bullets, each naming one item kind or arm with its numbers and what is likely going wrong (reason only from the numbers; say "not known from these numbers" when so);
- last line: the one kind or arm the engineer agent should work on next and why, or "nothing needs an engineer now".
No headings, no preamble. Only use numbers that are in the data.

DATA
{data}
{cases}"""

def main():
    every = int(sys.argv[1]) if len(sys.argv) > 1 else 240; w = 300
    H.tele("say", case="analyst", role="analyst", text="[analyst agent on duty: a findings report every %d minutes]" % (every // 60))
    while True:
        t0 = time.time()
        r = subprocess.run(["ssh", H.FLEET, "python3 - %d" % w], input=STATS, capture_output=True, text=True)
        data = (r.stdout or "").strip()
        if data.startswith("{"):
            H.tele("say", case="analyst", role="analyst", text="[reads the last %d s of picks, failures and brain errors]" % w)
            try: cases = "RECENT AGENT CASES\n" + "".join(open("ops_watch.log").read().splitlines(True)[-12:])[:1500]
            except OSError: cases = ""
            p = subprocess.run(["claude", "-p", PROMPT.format(w=w, data=data, cases=cases), *(["--model", AGENT_MODEL] if AGENT_MODEL else []), "--tools", "", "--setting-sources", "", "--strict-mcp-config"],
                               capture_output=True, text=True, timeout=300)
            text = (p.stdout or "").strip()
            if text:
                H.tele("case", case="analyst", stage="report", text=text[:1100]); print(time.strftime("%H:%M:%S"), text, flush=True)
                for line in text.splitlines()[:6]:
                    if line.strip(): H.tele("say", case="analyst", role="analyst", text=line.strip()[:300])
            else: print("no report:", (p.stderr or "")[-300:], flush=True)
        else: print("no stats:", (r.stderr or "")[-300:], flush=True)
        time.sleep(max(20, every - (time.time() - t0)))
main()
