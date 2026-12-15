#!/usr/bin/env python3
"""tools_agent.py - the analyst agent reads a whole shift's picks and misses and proposes new arm tools.
  tools_agent.py [--no-tele]
Reads the simulation host runs/current/telemetry.jsonl (read-only, niced), writes tools_report.md / tools_report.json next to this file,
and (unless --no-tele) puts the report on the Agents page: src agent, k case, case "tools", stage "report"."""
import json, subprocess, sys, time
import harness as H

STATS = r'''
import json,collections,os
AGENT_MODEL = os.environ.get("AGENT_MODEL", "")   # the agent model, set where it runs
R=((os.environ.get("VERRA_ROOT") or os.path.dirname(os.path.dirname(os.path.abspath(__file__)))) + "/runs/current/telemetry.jsonl")
sk={}; names={}; tote_sku={}; first=None; last=None
kind=collections.defaultdict(lambda:{"picks":0,"ok":0,"first_try":0,"tries":0,"shelved":0,"ok_by_tool":collections.Counter(),"miss":collections.Counter(),"programs":collections.Counter()})
pend=[]
for l in open(R,"rb"):
    if b'"k":"pick"' in l and b'"src":"cell"' in l:
        try: d=json.loads(l)
        except Exception: continue
        tote_sku[d["tote"]]=d["sku"]; k=kind[d["sku"]]; k["picks"]+=1; k["ok"]+=bool(d["ok"]); k["first_try"]+=bool(d["ok"] and d["tries"]==1); k["tries"]+=d["tries"]; k["shelved"]+=bool(d.get("exception"))
        if d["ok"]: k["ok_by_tool"][d.get("tool","?")]+=1
        k["programs"][d.get("skill","builtin")]+=1
        first=first or d["rx"]; last=d["rx"]
    elif b'"k":"miss"' in l and b'"src":"world"' in l:
        try: d=json.loads(l)
        except Exception: continue
        pend.append((d.get("tote"),d.get("tool","?"),d.get("why") or d.get("reason","?")))
    elif b'"k":"skus"' in l:
        try: d=json.loads(l)
        except Exception: continue
        for x in d["skus"]: sk[x["sku"]]=x["kind"]; names[x["kind"]]=x.get("name",x["kind"])+" (shape: "+x.get("shape","?")+")"
for tote,tool,why in pend:
    if tote in tote_sku: kind[tote_sku[tote]]["miss"][tool+": "+why]+=1
out={"hours":round((last-first)/3.6e12,2),"kinds":{}}
for s,v in kind.items():
    if not v["picks"]: continue
    n=sk.get(s,"sku%d"%s)
    out["kinds"][n]={"item":names.get(n,n),"order_lines":v["picks"],"picked_pct":round(100*v["ok"]/v["picks"],1),"first_try_pct":round(100*v["first_try"]/v["picks"],1),
      "tries_per_line":round(v["tries"]/v["picks"],2),"to_problem_shelf":v["shelved"],"picked_with":dict(v["ok_by_tool"]),"misses_by_tool_and_cause":dict(v["miss"].most_common(8)),"programs":dict(v["programs"].most_common(3))}
print(json.dumps(out))
'''
PROMPT = """You are the analyst agent of a fully automated warehouse run by QNX (60 mobile robots, 8 picking arms; the warehouse is simulated).
The arms have two tools today, swapped at a tool rack: a suction cup (18 mm radius, single cup) and a two-finger gripper (opens to about 110 mm).
Below are measured numbers for {hours} hours of a shift: for every kind of item, how many order lines, how many were picked, with which tool,
and every miss counted by tool and by the cause the floor recorded. Supplier notes per kind follow where known.

Your job: propose new tools for the arm that would remove the most misses. Rules:
- at most 3 tools, strongest first; each from one family: suction (cup diameter, number of cups, bellows travel), fingers (finger length, max opening, pad width, pad material), magnet (face size, pull force; steel items only);
- every claim must point at numbers in the data (which kind, which miss cause, how many misses). Do not invent numbers. Where the data cannot tell, say "not known from this data";
- for each tool say which kinds it is for, which miss cause it removes and why physically, what it would NOT fix, and one risk;
- then say how to test it before it goes on the floor (which kinds, against what).
Write for the operator in plain words: a two-sentence summary, then one short section per tool. No preamble. At most 330 words.
After the text, on its own lines, a fenced json block with a list of the tools: [{{"name":..., "family":..., "numbers":{{...}}, "for_kinds":[...], "misses_addressed":N}}].

DATA
{data}

SUPPLIER NOTES
{notes}"""

def main():
    r = subprocess.run(["ssh", H.FLEET, "nice -n 19 python3 -"], input=STATS, capture_output=True, text=True)
    data = (r.stdout or "").strip()
    if not data.startswith("{"): print("no stats:", (r.stderr or "")[-400:]); sys.exit(1)
    D = json.loads(data); open("tools_stats.json", "w").write(json.dumps(D, indent=1))
    try: cat = json.loads(H.ssh(f"cat ~/{H.VERRA}/agent/catalogue.json").stdout)
    except Exception: cat = {}
    worst = sorted(D["kinds"], key=lambda k: -sum(D["kinds"][k]["misses_by_tool_and_cause"].values()))[:10]
    notes = "\n".join(f"- {k}: {str(cat[k])[:400]}" for k in worst if k in cat) or "(none)"
    tele = "--no-tele" not in sys.argv
    if tele: H.tele("say", case="tools", role="analyst", text="[reads %.1f hours of the shift: every pick and every miss, by item kind, tool and cause]" % D["hours"])
    p = subprocess.run(["claude", "-p", PROMPT.format(hours=D["hours"], data=json.dumps(D["kinds"], indent=0), notes=notes), *(["--model", AGENT_MODEL] if AGENT_MODEL else []), "--tools", "", "--setting-sources", "", "--strict-mcp-config"],
                       capture_output=True, text=True, timeout=600)
    text = (p.stdout or "").strip()
    if not text: print("no report:", (p.stderr or "")[-400:]); sys.exit(1)
    stamp = time.strftime("%Y-%m-%d %H:%M")
    open("tools_report.md", "w").write(f"# New tools proposed by the analyst agent\n\nFrom {D['hours']} hours of the shift on the QNX floor (warehouse simulated). Written {stamp}.\n\n{text}\n")
    if "```json" in text:
        try: open("tools_report.json", "w").write(json.dumps(json.loads(text.split("```json", 1)[1].split("```", 1)[0]), indent=1))
        except Exception as e: print("json block unreadable:", e)
    print(text)
    if tele:
        H.tele("case", case="tools", stage="report", text=text.split("```json")[0][:3000])
        for line in text.split("```json")[0].splitlines()[:5]:
            if line.strip(): H.tele("say", case="tools", role="analyst", text=line.strip()[:300])
main()
