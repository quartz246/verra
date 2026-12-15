#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""check_feed.py RUN_DIR|telemetry.jsonl - checks a run log against what the hub and page read (contract v1.6).
Prints, per (src, kind), the count and every distinct problem with one example line. Python stdlib only."""
import collections, json, math, os, sys

path = sys.argv[1]
if os.path.isdir(path):
    path = os.path.join(path, "telemetry.jsonl")
num = lambda v: isinstance(v, (int, float)) and not isinstance(v, bool) and math.isfinite(v)
isint = lambda v: isinstance(v, int) and not isinstance(v, bool)
CELLS = {}; LAST_TOOL = {}
counts = collections.Counter(); probs = collections.OrderedDict(); W = H = None; robots_n = None; skus_n = 24
first_rx = last_rx = None; seen_parts = collections.defaultdict(set)


def bad(key, line):
    probs.setdefault(key, [0, line[:400]]); probs[key][0] += 1


def need(m, line, keys):
    for k, test, what in keys:
        if k not in m:
            bad("%s %s: missing key '%s'" % (m.get("src"), m.get("k"), k), line)
        elif not test(m[k]):
            bad("%s %s: key '%s' is not %s (got %r)" % (m.get("src"), m.get("k"), k, what, m[k] if len(repr(m[k])) < 60 else repr(m[k])[:60]), line)


inmap = lambda x, y: W is None or (-0.5 <= x <= W * 0.5 + 0.5 and -0.5 <= y <= H * 0.5 + 0.5)
with open(path, errors="replace") as f:
    for line in f:
        line = line.strip()
        try:
            m = json.loads(line)
        except ValueError:
            bad("unparseable line", line); continue
        src, k = m.get("src"), m.get("k")
        counts[(src, k)] += 1
        rx = m.get("rx"); first_rx = first_rx or rx; last_rx = rx
        if not isint(m.get("t")) and k != "totes":
            bad("%s %s: 't' is not integer ns" % (src, k), line)
        if k == "map":
            need(m, line, [("w", isint, "int"), ("h", isint, "int"), ("rows", lambda v: isinstance(v, list), "list")])
            if m.get("part", 0) == 0:
                need(m, line, [("cells", lambda v: isinstance(v, list) and all(isinstance(c, dict) and {"id", "bin", "order", "base"} <= set(c) for c in v), "list of {id,bin,order,base}"),
                               ("target", lambda v: v in ("qnx-qemu", "qnx-pi4", "linux"), "qnx-qemu|qnx-pi4|linux"),
                               ("robots", isint, "int"), ("skus", isint, "int"), ("specs", lambda v: isinstance(v, dict), "object (v1.3)"),
                               ("scenario", lambda v: isinstance(v, str), "string (v1.3)"), ("fixed", lambda v: isinstance(v, dict), "object (v1.3a)"),
                               ("manual", lambda v: isinstance(v, list) and len(v) == 2, "[x,y]"), ("outbound", lambda v: isinstance(v, list) and len(v) == 2, "[x,y]")])
                if isint(m.get("w")): W, H = m["w"], m["h"]
                if isinstance(m.get("cells"), list): CELLS.update({c["id"]: c for c in m["cells"] if isinstance(c, dict) and "id" in c})
                if isint(m.get("robots")): robots_n = m["robots"]
                if isint(m.get("skus")): skus_n = m["skus"]
            if isinstance(m.get("rows"), list) and isint(m.get("w")) and any(len(r) != m["w"] for r in m["rows"]):
                bad("brain map: a row length differs from w", line)
            if "parts" in m: seen_parts[m.get("t")].add(m.get("part"))
        elif k == "robots":
            r = m.get("r")
            if not isinstance(r, list): bad("brain robots: 'r' not a list", line); continue
            if len(r) > 20: bad("brain robots: more than 20 robots in one datagram", line)
            for e in r:
                if not (isinstance(e, list) and len(e) >= 6 and isint(e[0]) and all(num(v) for v in e[1:6])):
                    bad("brain robots: entry is not [id,x,y,heading,state,tote] numbers", line); break
                if not inmap(e[1], e[2]): bad("brain robots: x,y outside the map (units? metres expected)", line); break
                if abs(e[3]) > 7: bad("brain robots: heading outside +-2pi (radians expected)", line); break
                if e[4] not in range(7): bad("brain robots: state not 0..6", line); break
        elif k == "totes":
            lst = m.get("totes", m.get("t"))
            if not isinstance(m.get("totes"), list): bad("brain totes: list not under 'totes' (clashes with the 't' timestamp)", line)
            for e in lst if isinstance(lst, list) else [None]:
                if not (isinstance(e, list) and len(e) >= 5 and all(num(v) for v in e[:5])):
                    bad("brain totes: entry is not [tote,x,y,where,sku]", line); break
                if e[3] not in range(6): bad("brain totes: where not 0..5", line); break
                if e[3] != 1 and not inmap(e[1], e[2]): bad("brain totes: x,y outside the map", line); break
        elif k == "metric":
            need(m, line, [(x, num, "number") for x in ("lines_done", "lines_per_hour", "orders_done", "robots_alive", "restarts", "collisions", "help_open", "sim_speed")]
                 + [("layer", lambda v: isinstance(v, list) and len(v) == 4, "[n1..n4]"), ("exceptions", num, "number (v1.5)"),
                    ("robot_speed", num, "number (v1.3)"), ("arm_speed", num, "number (v1.3)"), ("robots", num, "number (v1.3)")])
        elif k == "order":
            need(m, line, [("ev", lambda v: v in ("new", "line_assigned", "line_done", "line_manual", "line_exception", "done"), "a known ev"),
                           ("order", isint, "int")])
            if m.get("ev") == "new":
                if "lines" in m:
                    need(m, line, [("lines", lambda v: isinstance(v, list) and all(isint(x) and 0 <= x < skus_n for x in v), "[sku,...]")])
                else:
                    need(m, line, [("line", isint, "int"), ("sku", lambda v: isint(v) and 0 <= v < skus_n, "sku 0..S-1")])
            elif m.get("ev") != "done":
                need(m, line, [("line", isint, "int"), ("sku", lambda v: isint(v) and 0 <= v < skus_n, "sku 0..S-1")])
        elif k in ("robot_down", "robot_up"):
            need(m, line, [("robot", isint, "int"), ("pid", isint, "int")])
        elif k == "person":
            need(m, line, [("x", num, "metres"), ("y", num, "metres")])
        elif k == "joints":
            if isinstance(m.get("tool"), list) and len(m["tool"]) == 3: LAST_TOOL[m.get("cell")] = m["tool"]
            need(m, line, [("cell", isint, "int"), ("q", lambda v: isinstance(v, list) and len(v) == 4 and all(num(x) and abs(x) < 7 for x in v), "[yaw,sh,el,wrist] radians"),
                           ("tool", lambda v: isinstance(v, list) and len(v) == 3 and all(num(x) for x in v), "[x,y,z] metres")])
            q, t = m.get("q"), m.get("tool")
            if isinstance(q, list) and len(q) == 4 and isinstance(t, list) and len(t) == 3 and all(num(x) for x in q + t):
                r = 0.80 * math.cos(q[1]) + 0.70 * math.cos(q[1] + q[2])
                fk = (r * math.cos(q[0]), r * math.sin(q[0]), 0.55 + 0.80 * math.sin(q[1]) + 0.70 * math.sin(q[1] + q[2]) - 0.22)
                if math.dist(fk, t) > 0.01: bad("cell joints: tool differs from FK(q) by > 1 cm (verra.h convention?)", line)
                if abs(q[3] - (-math.pi / 2 - q[1] - q[2])) > 0.05: bad("cell joints: wrist != -pi/2 - sh - el (cup not hanging straight)", line)
        elif k == "vision":
            need(m, line, [("cell", isint, "int"), ("task", isint, "int"), ("method", lambda v: v in ("rule", "net"), "rule|net"),
                           ("x", num, "metres"), ("y", num, "metres"), ("score", num, "number"), ("ms", num, "ms"), ("layer", isint, "int")])
        elif k == "pick":
            need(m, line, [("cell", isint, "int"), ("task", isint, "int"), ("ok", lambda v: isinstance(v, bool), "bool"),
                           ("layer", lambda v: v in (1, 2, 3, 4), "1..4"), ("tool", lambda v: v in ("suction", "fingers"), "suction|fingers (v1.5)"),
                           ("skill", lambda v: isinstance(v, str), "string (v1.6)")])
        elif k == "help":
            if "resolved" in m:
                need(m, line, [("req", isint, "int"), ("resolved", lambda v: v in ("answered", "timeout", "manual"), "answered|timeout|manual (v1.4)")])
            else:
                need(m, line, [("cell", isint, "int"), ("req", isint, "int"), ("frame", lambda v: isinstance(v, str) and v.startswith("frames/") and v.endswith(".f32"), "frames/<name>.f32"),
                               ("w", isint, "int"), ("h", isint, "int"), ("x0", num, "metres"), ("y0", num, "metres"), ("res", num, "metres/px"),
                               ("zfloor", num, "metres"), ("zmax", num, "metres")])
                fr = os.path.join(os.path.dirname(path), str(m.get("frame")))
                if isinstance(m.get("frame"), str) and not os.path.isfile(fr):
                    bad("cell help: frame file not in the run folder", line)
                elif isint(m.get("w")) and isint(m.get("h")) and os.path.getsize(fr) != 4 * m["w"] * m["h"]:
                    bad("cell help: frame file size != 4*w*h", line)
        elif k == "loop":
            need(m, line, [(x, num, "number") for x in ("cell", "ticks", "late_us_p50", "late_us_p99", "late_us_max", "missed")])
        elif k == "bin":
            need(m, line, [("tote", isint, "int"), ("items", lambda v: isinstance(v, list) and all(isinstance(i, list) and len(i) >= 9 for i in v), "[[item,kind,x,y,z,rz,sx,sy,sz]]")])
        elif k == "skus":
            need(m, line, [("skus", lambda v: isinstance(v, list) and all(isinstance(x, dict) and {"sku", "name", "shape"} <= set(x) for x in v), "[{sku,kind,name,shape}]")])
        elif k in ("attach", "release"):
            need(m, line, [("cell", isint, "int"), ("item", isint, "int"), ("tote", isint, "int")])
            c, tl = CELLS.get(m.get("cell")), LAST_TOOL.get(m.get("cell"))
            if c and tl:                     # the arm must be over the map's dock: bin for attach, order for release
                dock = c["bin"] if k == "attach" else c["order"]
                wx, wy = c["base"][0] + tl[0], c["base"][1] + tl[1]
                if math.hypot(wx - dock[0], wy - dock[1]) > 0.3:
                    bad("world %s: tool at (%.2f, %.2f) is %.2f m from the map's %s dock (%.2f, %.2f)%s" % (k, wx, wy, math.hypot(wx - dock[0], wy - dock[1]),
                        "bin" if k == "attach" else "order", dock[0], dock[1], " - OUTSIDE THE MAP" if not inmap(wx, wy) or (H and wy > H * 0.5 - 0.5) else ""), line)
        elif k == "adapt":
            need(m, line, [("kind", lambda v: isinstance(v, str), "string"), ("sku", isint, "int"), ("exceptions", num, "number"), ("picks", num, "number")])
        elif k == "gate":
            need(m, line, [("job", lambda v: v is not None, "id"), ("try", isint, "int"), ("pass", lambda v: isinstance(v, bool), "bool"), ("why", lambda v: isinstance(v, str), "string")])
        elif k == "deploy":
            need(m, line, [("skill", lambda v: isinstance(v, str), "string"), ("version", isint, "int"), ("sha256", lambda v: isinstance(v, str) and len(v) == 64, "hex sha256")])
        elif k == "trace":
            need(m, line, [("ev", lambda v: isinstance(v, str), "string"), ("why", lambda v: isinstance(v, str) and len(v) <= 160, "string <= 120 chars (v1.8)")])
            if not (isint(m.get("robot")) or isint(m.get("cell"))): bad("%s trace: neither robot nor cell" % src, line)
        elif k == "route":
            need(m, line, [("robot", isint, "int"), ("path", lambda v: isinstance(v, list) and all(isinstance(p, list) and len(p) >= 2 and inmap(p[0], p[1]) for p in v), "[[x,y],...] metres in the map")])
        elif k == "watch":
            need(m, line, [("status", lambda v: isinstance(v, dict), "object"), ("cmd", lambda v: isinstance(v, dict), "object")])
        elif k in ("cmd", "start", "rollback", "help_answer", "miss", "ipc", "load", "nudge"):
            pass
        else:
            bad("unknown kind (ignored by the page): %s %s" % (src, k), line)

dur = (last_rx - first_rx) / 1e9 if first_rx and last_rx else 0
print("file %s  lines %d  span %.1f s" % (path, sum(counts.values()), dur))
for (s, k), n in sorted(counts.items(), key=lambda x: -x[1]):
    print("  %-6s %-12s %7d  (%.1f/s)" % (s, k, n, n / dur if dur else 0))
expected = {("brain", "map"), ("brain", "robots"), ("brain", "totes"), ("brain", "metric"), ("brain", "order"), ("cell", "joints"),
            ("cell", "vision"), ("cell", "pick"), ("cell", "loop"), ("world", "bin"), ("world", "skus")}
for e in sorted(expected - set(counts)):
    print("  NOT SEEN: %s %s" % e)
print("problems: %d distinct" % len(probs))
for key, (n, ex) in probs.items():
    print("- %s  [x%d]\n    e.g. %s" % (key, n, ex))
