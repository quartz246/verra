#!/usr/bin/env python3
"""field_text.py <field dir> <out dir> - turn a kind_report folder into text an engineer (or the agent) can read:
height maps as small grids in millimetres above the tote floor, every attempt marked, and what held. No truth added."""
import json, sys, os, collections
import numpy as np
src, out = sys.argv[1], sys.argv[2]
os.makedirs(out, exist_ok=True)
frames = {f["file"]: f for f in json.load(open(os.path.join(src, "frames.json")))}
att = [json.loads(l) for l in open(os.path.join(src, "attempts.jsonl"))]
lines = [json.loads(l) for l in open(os.path.join(src, "lines.jsonl"))]
by = collections.defaultdict(list)
for a in att: by[a["frame"]].append(a)
def local(a):
    f = frames[a["frame"]]; z = np.fromfile(os.path.join(src, a["frame"]), dtype="<f4").reshape(f["h"], f["w"])
    i = int((a["x"] - f["x0"]) / f["res"]); j = int((a["y"] - f["y0"]) / f["res"]); r = 6
    p = z[max(0, j-r):j+r+1, max(0, i-r):i+r+1]; p = p[np.isfinite(p)]
    return (float(p.max() - p.min()) * 1000 if p.size else 0.0), (float(z[j, i] - f["zfloor"]) * 1000 if 0 <= j < f["h"] and 0 <= i < f["w"] else 0.0)
rows = []
for a in att:
    rough, h = local(a); rows.append((a["tool"], a["layer"], a["held"], rough, h, a.get("open", 0)))
with open(os.path.join(out, "README.md"), "w") as o:
    o.write(open(os.path.join(src, "README.md")).read().split("\n")[0] + "\n\n")
    o.write("What the cell saw and tried on this item with the built-in chooser. Simulated world. No hidden truth:\n"
            "only camera frames, the points it tried, and whether the item came up.\n\n")
    n = len(lines); ok = sum(l["ok"] for l in lines)
    o.write(f"Lines: {n}, finished {ok} ({100*ok/n:.0f}%), exceptions {sum(l['exception'] for l in lines)}, "
            f"tries per line {len(att)/n:.2f}.\n\n## Attempts by tool\n")
    for tool in ("suction", "fingers"):
        t = [r for r in rows if r[0] == tool]
        if t: o.write(f"- {tool}: {len(t)} attempts, {sum(r[2] for r in t)} held ({100*sum(r[2] for r in t)/len(t):.0f}%)\n")
    o.write("\n## What separated held from missed (height range within 18 mm of the point, in mm; height above the tote floor, mm)\n")
    for tool in ("suction", "fingers"):
        for held in (True, False):
            t = [r for r in rows if r[0] == tool and r[2] == held]
            if t:
                o.write(f"- {tool} {'held' if held else 'missed'} (n={len(t)}): local height range median {np.median([r[3] for r in t]):.1f} mm "
                        f"(quartiles {np.percentile([r[3] for r in t],25):.1f}-{np.percentile([r[3] for r in t],75):.1f}); "
                        f"height above floor median {np.median([r[4] for r in t]):.0f} mm"
                        + (f"; finger opening median {np.median([r[5] for r in t])*1000:.0f} mm" if tool == "fingers" else "") + "\n")
    o.write("\n## Frames\n`frame_NN.txt`: the height map, one number per 9 mm x 9 mm (3x3 pixels, the maximum), in mm above the tote floor,\n"
            "row 0 at the top is the largest y. Attempts on that frame are listed with their cell-frame coordinates.\n")
k = 0
for fn, al in list(by.items())[:10]:
    f = frames[fn]; z = np.fromfile(os.path.join(src, fn), dtype="<f4").reshape(f["h"], f["w"])
    z = np.nan_to_num(z, nan=f["zfloor"]); H, W = (f["h"] // 3) * 3, (f["w"] // 3) * 3
    g = ((z[:H, :W].reshape(H // 3, 3, W // 3, 3).max(axis=(1, 3)) - f["zfloor"]) * 1000).round().astype(int)[::-1]
    with open(os.path.join(out, f"frame_{k:02d}.txt"), "w") as o:
        o.write(f"frame for line {f['line']}; x0={f['x0']} y0={f['y0']} res={f['res']} m/pixel, {f['w']}x{f['h']} pixels; tote interior x {f['tote'][0]}..{f['tote'][2]}, y {f['tote'][1]}..{f['tote'][3]}; zfloor {f['zfloor']}\n")
        for a in al:
            o.write(f"attempt layer {a['layer']} {a['tool']} at x={a['x']:.3f} y={a['y']:.3f} z={a['z']:.3f}" + (f" yaw={a['yaw']:.2f} open={a['open']:.3f}" if a['tool'] == 'fingers' else "") + f" -> {'HELD' if a['held'] else 'missed'}\n")
        o.write("heights (mm above floor), each cell 9 mm:\n")
        for row in g: o.write(" ".join(f"{v:3d}" for v in row) + "\n")
    k += 1
print("wrote", out, k, "frames")
