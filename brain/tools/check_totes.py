#!/usr/bin/env python3
"""check_totes.py <run dir> - every rack tote in `brain totes` must sit on a '#' cell of `brain map`; prints rates."""
import json, sys, collections
rows, w, h, totes, kinds, t0, t1, gm = {}, 0, 0, {}, collections.Counter(), None, None, 0.5
for line in open(sys.argv[1] + "/telemetry.jsonl"):
    o = json.loads(line)
    if o.get("src") != "brain": continue
    kinds[o["k"]] += 1
    t0 = t0 or o["t"]; t1 = o["t"]
    if o["k"] == "map":
        w, h = o["w"], o["h"]
        gm = o.get("fixed", {}).get("grid_m", gm)
        for k, r in enumerate(o["rows"]): rows[o["row0"] + k] = r
    if o["k"] == "totes":
        for e in o["totes"]: totes[e[0]] = e
span = (t1 - t0) / 1e9
bad = [e for e in totes.values() if e[3] == 0 and rows.get(int(e[2] / gm), "")[int(e[1] / gm):int(e[1] / gm) + 1] != "#"]
racks = sum(r.count("#") for r in rows.values())
at3 = collections.Counter((round(e[1], 2), round(e[2], 2)) for e in totes.values() if e[3] == 3)
print("order docks holding >1 tote (last state):", [k for k, v in at3.items() if v > 1])
print(f"map {w}x{h}, grid {gm} m, rack cells {racks}, totes seen {len(totes)}, rack totes off a '#': {len(bad)}", bad[:3])
for k, n in kinds.most_common(): print(f"  brain {k:12s} {n / span:6.2f}/s")
