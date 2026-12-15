#!/usr/bin/env python3
"""floorgen.py - the layout-builder engine: a small spec of zones -> a Verra floor file, or one clear reason.

  floorgen.py --spec spec.json --out brain/scenarios/user_<id>.map     prints a JSON summary on stdout
  floorgen.py --spec spec.json --dry                                   counts only, writes nothing

spec = {"name": "user_7", "w": 64, "h": 40,                           w 24..128, h 16..80 (grid cells, 0.75 m)
        "zones": [{"name": "storage"|"picking"|"shipping"|"parking"|"problem shelf", "x0":, "y0":, "x1":, "y1":}, ...],
        "rack_depth": 1|2, "aisle": 1|2, "rack_run": "ns"|"ew", "arms": 1..8, "robots": N,
        "outbound_label": "outbound" (optional), "cross_every": 10 (optional, bays between cross aisles)}
Zone boxes are grid cells, inclusive, y up (row 0 at the bottom).

How a floor is built (every road is one-way, so robots never meet head-on):
  - a clockwise ring road just inside the outer wall; a clockwise ring road around every zone (a zone touching
    the outer ring shares it); a zone ring that does not touch the outer ring gets two straight one-way
    connectors (one out, one in) to the outer ring
  - storage: one-way aisles (alternating directions) with rack bays on both sides, rack_depth bays deep,
    cross aisles every `cross_every` bays; parking: the same pattern with parking pockets
  - picking: `arms` modules stacked 3 rows apart; each has a bin lane from the left road into dock C, the
    order dock O in the next cell, an order lane from the right road, exits back to both roads; the arm base
    stands behind the line between C and O
  - shipping: outbound docks X (up to 3) with their lanes, the empty-order-tote stack E (v2.1), and the problem shelf M if there is no problem-shelf zone
  - a walkway in the longest free strip
The result is checked with the same rules as vr_brain's loader (strong connectivity of every road, every dock
reachable with queue cells, pockets for the fleet, enough racks and aisles); anything else is a reason.
"""
import json, os, sys

D = {'>': (1, 0), '<': (-1, 0), '^': (0, 1), 'v': (0, -1)}
DIRBITS = {'>': 1, '^': 2, '<': 4, 'v': 8}
CROSS = {('>', '^'): 'a', ('>', 'v'): 'b', ('<', '^'): 'c', ('<', 'v'): 'd'}
ROADDIRS = {'>': 1, '^': 2, '<': 4, 'v': 8, 'a': 3, 'b': 9, 'c': 6, 'd': 12}
STEP = {1: (1, 0), 2: (0, 1), 4: (-1, 0), 8: (0, -1)}
OPP = {1: 4, 4: 1, 2: 8, 8: 2}
ZONE_KINDS = ("storage", "picking", "shipping", "parking", "problem shelf")


class Reject(Exception):
    pass


class Grid:
    def __init__(s, w, h):
        s.w, s.h = w, h
        s.g = [['W'] * w for _ in range(h)]

    def get(s, x, y):
        return s.g[y][x] if 0 <= x < s.w and 0 <= y < s.h else None

    def set(s, x, y, ch):
        s.g[y][x] = ch

    def road(s, x, y, arrow):
        """lay a one-way road cell; a crossing of a horizontal and a vertical road gets both moves"""
        cur = s.g[y][x]
        if cur == arrow or cur in 'abcd' and ROADDIRS[cur] & DIRBITS[arrow]:
            return True
        if cur in D:
            hz = arrow if arrow in '<>' else cur
            vt = arrow if arrow in '^v' else cur
            if hz in '<>' and vt in '^v':
                s.g[y][x] = CROSS[(hz, vt)]
                return True
            return False                      # opposite directions on one cell: not allowed
        if cur in 'abcd':
            return False
        s.g[y][x] = arrow
        return True


def check(grid, robots, ncells_needed, docks):
    """the brain loader's rules, in Python: moves, strong connectivity, queues. returns (ok, reason, stats)"""
    w, h, g = grid.w, grid.h, grid.g
    dirs = [[0] * w for _ in range(h)]
    isroad = lambda c: c in ROADDIRS
    isdock = lambda c: c in 'COMXE'
    for y in range(h):
        for x in range(w):
            c = g[y][x]
            if isroad(c):
                ok = 0
                for b, (dx, dy) in STEP.items():
                    if not ROADDIRS[c] & b:
                        continue
                    t = grid.get(x + dx, y + dy)
                    if t and (isdock(t) or (isroad(t) and not ROADDIRS[t] & OPP[b])):
                        ok |= b
                dirs[y][x] = ok
    for y in range(h):
        for x in range(w):
            c = g[y][x]
            if c in '#K':
                for b, (dx, dy) in STEP.items():
                    t = grid.get(x + dx, y + dy)
                    if t and isroad(t):
                        dirs[y][x] |= b
                        dirs[y + dy][x + dx] |= OPP[b]
            elif isdock(c):
                for b, (dx, dy) in STEP.items():
                    t = grid.get(x + dx, y + dy)
                    if t and isroad(t) and not dirs[y + dy][x + dx] & OPP[b]:
                        dirs[y][x] |= b
    cells = [(x, y) for y in range(h) for x in range(w) if dirs[y][x]]
    if not cells:
        return False, "no roads at all", {}
    def bfs(start, rev):
        seen = {start}; q = [start]
        while q:
            x, y = q.pop()
            for b, (dx, dy) in STEP.items():
                if not rev:
                    if dirs[y][x] & b:
                        n = (x + dx, y + dy)
                        if n not in seen: seen.add(n); q.append(n)
                else:
                    p = (x + dx, y + dy)
                    if 0 <= p[0] < w and 0 <= p[1] < h and dirs[p[1]][p[0]] & OPP[b] and p not in seen:
                        seen.add(p); q.append(p)
        return seen
    fw, rv = bfs(cells[0], False), bfs(cells[0], True)
    for c in cells:
        if c not in fw or c not in rv:
            return False, f"cell {c[0]},{c[1]} ('{g[c[1]][c[0]]}') is cut off from the road network", {}
    # every dock needs 2 lane cells pointing into it
    for name, (x, y) in docks:
        q = 0; cur = (x, y)
        for _ in range(2):
            found = None
            for b, (dx, dy) in STEP.items():
                p = (cur[0] + dx, cur[1] + dy)
                if grid.get(*p) and isroad(grid.get(*p)) and dirs[p[1]][p[0]] & OPP[b]:
                    found = p; break
            if not found: break
            q += 1; cur = found
        if q < 2:
            return False, f"{name} at {x},{y} needs 2 lane cells leading into it", {}
    racks = sum(r.count('#') for r in g); pockets = sum(r.count('K') for r in g)
    roads = sum(1 for y in range(h) for x in range(w) if isroad(g[y][x]))
    if pockets < robots:
        return False, f"{pockets} parking pockets for {robots} robots: make the parking zone bigger (every robot needs a pocket)", {}
    if racks < 48:
        return False, f"only {racks} rack bays: storage needs room for at least 48 (2 totes per item kind)", {}
    return True, "", {"rack_bays": racks, "pockets": pockets, "road_cells": roads}


def build(spec):
    w, h = int(spec.get("w", 64)), int(spec.get("h", 40))
    if not (24 <= w <= 128 and 16 <= h <= 80):         # the brain loader takes up to 128 x 80 (MAP_MAXW x MAP_MAXH)
        raise Reject(f"floor size {w}x{h} outside 24..128 x 16..80 cells")
    depth = int(spec.get("rack_depth", 2)); aisle = int(spec.get("aisle", 1)); run = spec.get("rack_run", "ns")
    arms = int(spec.get("arms", 3)); robots = int(spec.get("robots", 53)); cross_every = int(spec.get("cross_every", 10))
    if depth not in (1, 2) or aisle not in (1, 2) or run not in ("ns", "ew"):
        raise Reject("rack_depth must be 1 or 2, aisle 1 or 2, rack_run 'ns' or 'ew'")
    if not 1 <= arms <= 8:
        raise Reject("arms must be 1..8")
    zones = []
    for z in spec.get("zones", []):
        n = z.get("name")
        if n not in ZONE_KINDS:
            raise Reject(f"unknown zone '{n}' (storage, picking, shipping, parking, problem shelf)")
        if "rect" in z: x0, y0, x1, y1 = (int(v) for v in z["rect"])
        else: x0, y0, x1, y1 = (int(z[k]) for k in ("x0", "y0", "x1", "y1"))
        if x0 > x1: x0, x1 = x1, x0
        if y0 > y1: y0, y1 = y1, y0
        if x0 < 2 or y0 < 2 or x1 > w - 3 or y1 > h - 3:
            raise Reject(f"{n} zone must stay 2 cells inside the outer wall (room for the outer ring road)")
        zones.append({"name": n, "x0": x0, "y0": y0, "x1": x1, "y1": y1})
    for need in ("storage", "picking", "shipping"):
        if not any(z["name"] == need for z in zones):
            raise Reject(f"draw a {need} zone")
    if not any(z["name"] == "parking" for z in zones):        # auto-place parking along the bottom, then the top
        rows = max(2, min(6, (robots + (w - 4) * 2 // 3 - 1) // ((w - 4) * 2 // 3) * 2))
        for (py0, py1) in ((2, 1 + rows), (h - 2 - rows, h - 3)):
            cand = {"name": "parking", "x0": 2, "y0": py0, "x1": w - 3, "y1": py1}
            if all(not (cand["x0"] - 2 <= z["x1"] and z["x0"] - 2 <= cand["x1"] and cand["y0"] - 2 <= z["y1"] and z["y0"] - 2 <= cand["y1"]) for z in zones):
                zones.append(cand); break
        else:
            raise Reject("no room for parking: draw a parking zone (or leave a free strip along the bottom)")
    for i, a in enumerate(zones):                 # rings must not overlap: 2 free cells between zones
        for b in zones[i + 1:]:
            if a["x0"] - 2 <= b["x1"] and b["x0"] - 2 <= a["x1"] and a["y0"] - 2 <= b["y1"] and b["y0"] - 2 <= a["y1"]:
                raise Reject(f"{a['name']} and {b['name']} zones are too close: leave 2 free cells between zones (room for their ring roads)")
    G = Grid(w, h)
    inzone = lambda x, y: any(z["x0"] <= x <= z["x1"] and z["y0"] <= y <= z["y1"] for z in zones)

    def ring(x0, y0, x1, y1):                     # clockwise: top east, right south, bottom west, left north
        for x in range(x0, x1 + 1):
            G.road(x, y1, '>'); G.road(x, y0, '<')
        for y in range(y0, y1 + 1):
            G.road(x1, y, 'v'); G.road(x0, y, '^')
    ring(1, 1, w - 2, h - 2)
    for z in zones:
        ring(z["x0"] - 1, z["y0"] - 1, z["x1"] + 1, z["y1"] + 1)

    cells, docks, meta = [], [], []

    def fill_bays(z, ch):
        """aisles + bays inside zone z (storage: racks; parking: pockets)"""
        x0, y0, x1, y1 = z["x0"], z["y0"], z["x1"], z["y1"]
        d, a = (depth, aisle) if ch == '#' else (2, 1)
        r = run if ch == '#' else "ns"
        # in 'ew' work in transposed coordinates
        T = (lambda u, v: (u, v)) if r == "ns" else (lambda u, v: (v, u))
        U0, U1, V0, V1 = (x0, x1, y0, y1) if r == "ns" else (y0, y1, x0, x1)
        up, down = ('^', 'v') if r == "ns" else ('>', '<')
        cross_a, cross_b = ('>', '<') if r == "ns" else ('^', 'v')
        k, u = 0, U0
        aisles = []
        while u <= U1:
            for j in range(a):
                if u + j > U1: break
                arrow = up if (k + j) % 2 == 0 else down
                aisles.append((u + j, arrow))
            k += a
            u += a + d
        for uu, arrow in aisles:
            for vv in range(V0, V1 + 1):
                G.road(*T(uu, vv), arrow)
            # connect to the ring at both ends
            G.road(*T(uu, V0 - 1), arrow); G.road(*T(uu, V1 + 1), arrow)
        ncross = 0
        for vv in range(V0 + cross_every, V1 - 1, cross_every + 1):
            arrow = cross_a if ncross % 2 == 0 else cross_b
            for uu in range(U0 - 1, U1 + 2):
                G.road(*T(uu, vv), arrow)
            ncross += 1
        for uu in range(U0, U1 + 1):
            for vv in range(V0, V1 + 1):
                x, y = T(uu, vv)
                if G.g[y][x] == 'W':
                    G.set(x, y, ch)

    def picking(z):
        x0, y0, x1, y1 = z["x0"], z["y0"], z["x1"], z["y1"]
        zw, zh = x1 - x0 + 1, y1 - y0 + 1
        q = min(5, (zw - 4) // 2)
        if q < 2:
            raise Reject(f"picking zone {zw} cells wide: needs at least 8 (two lanes of 2 + 2 docks + 2 roads)")
        if zh < 3 * arms:
            raise Reject(f"picking zone {zh} rows tall fits {zh // 3} arms, {arms} asked (3 rows per arm)")
        xL, xR = x0, x0 + 2 * q + 3
        for y in range(y0 - 1, y1 + 2):
            G.road(xL, y, '^'); G.road(xR, y, '^')
        pitch = max(3, zh // arms)                # spread the arms over the zone: room around each one
        top_gap = max(0, (zh - pitch * (arms - 1) - 3) // 2)
        for k in range(arms):
            yc = y1 - 1 - top_gap - pitch * k
            xc, xo = xL + q + 1, xL + q + 2
            for x in range(xL + 1, xc): G.set(x, yc, '>')
            G.set(xc, yc, 'C'); G.set(xo, yc, 'O')
            for x in range(xo + 1, xR): G.set(x, yc, '<')
            G.road(xL, yc, '>'); G.road(xR, yc, '<')
            for x in range(xL + 1, xc + 1): G.set(x, yc - 1, '<')
            for x in range(xo, xR): G.set(x, yc - 1, '>')
            cells.append((k, xc, yc, xo, yc, xc, yc + 1))
            docks.append((f"arm {k} bin dock", (xc, yc))); docks.append((f"arm {k} order dock", (xo, yc)))

    def dock_module(z, items):
        """items: list of (char, label); lanes stacked from the top of the zone"""
        x0, y0, x1, y1 = z["x0"], z["y0"], z["x1"], z["y1"]
        zw, zh = x1 - x0 + 1, y1 - y0 + 1
        if zw < 4:
            raise Reject(f"{z['name']} zone {zw} cells wide: needs at least 4 (road + 2 lane cells + dock)")
        if zh < 3 * len(items):
            raise Reject(f"{z['name']} zone {zh} rows tall: needs {3 * len(items)} for {', '.join(l for _, l in items)}")
        for y in range(y0 - 1, y1 + 2):
            G.road(x0, y, 'v')
        out = []
        for i, (ch, label) in enumerate(items):
            y = y1 - 1 - 3 * i
            xd = x1
            for x in range(x0 + 1, xd): G.set(x, y, '>')
            G.set(xd, y, ch)
            for x in range(x0 + 1, xd + 1): G.set(x, y - 1, '<')
            G.road(x0, y, '>')
            docks.append((label, (xd, y)))
            out.append((ch, xd, y))
        return out

    has_prob = any(z["name"] == "problem shelf" for z in zones)
    for z in zones:
        if z["name"] == "storage": fill_bays(z, '#')
        elif z["name"] == "parking": fill_bays(z, 'K')
        elif z["name"] == "picking": picking(z)
        elif z["name"] == "shipping":
            # as many outbound docks as fit (up to 3): one dock cannot ship the order totes of a busy floor
            zh = z["y1"] - z["y0"] + 1
            # v2.1: plus the empty-order-tote stack E (robots fetch empty order totes there), when there is room for 2+ docks
            room = (zh // 3) - (0 if has_prob else 1)
            has_e = room >= 2
            nx = max(1, min(3, room - (1 if has_e else 0)))
            items = [('X', f"outbound dock {k}") for k in range(nx)] + ([('E', "empty order totes")] if has_e else []) + ([] if has_prob else [('M', "problem shelf")])
            for ch, x, y in dock_module(z, items):
                meta.append(f"{ {'X': 'outbound', 'E': 'empties', 'M': 'exceptions'}[ch] } {x} {y}")
        elif z["name"] == "problem shelf":
            for ch, x, y in dock_module(z, [('M', "problem shelf")]):
                meta.append(f"exceptions {x} {y}")
    if sum(1 for z in zones if z["name"] == "picking") > 1 or sum(1 for z in zones if z["name"] == "shipping") > 1:
        raise Reject("draw one picking zone and one shipping zone")

    # connectors for zone rings that do not touch the outer ring
    def touches_outer(z):
        return z["x0"] - 1 == 1 or z["y0"] - 1 == 1 or z["x1"] + 1 == w - 2 or z["y1"] + 1 == h - 2
    def line_ok(cells_, along):
        for (x, y) in cells_:
            c = G.g[y][x]
            if inzone(x, y) or c in 'abcd#KCOMXEH':
                return False
            if c in D and (c in '<>') == (along in '<>'):
                return False                   # parallel road: cannot share
        return True
    for z in zones:
        if touches_outer(z):
            continue
        x0, y0, x1, y1 = z["x0"] - 1, z["y0"] - 1, z["x1"] + 1, z["y1"] + 1
        cand = []                              # (side, list of cells from ring outwards (excl. ring & outer), out_arrow)
        for x in range(x0 + 1, x1):
            cand.append(([(x, y) for y in range(y1 + 1, h - 2)], '^', (x, y1), (x, h - 2)))
            cand.append(([(x, y) for y in range(y0 - 1, 1, -1)], 'v', (x, y0), (x, 1)))
        for y in range(y0 + 1, y1):
            cand.append(([(x, y) for x in range(x1 + 1, w - 2)], '>', (x1, y), (w - 2, y)))
            cand.append(([(x, y) for x in range(x0 - 1, 1, -1)], '<', (x0, y), (1, y)))
        good = [c for c in cand if line_ok(c[0], c[1])]
        if len(good) < 2:
            raise Reject(f"{z['name']} zone is boxed in: leave two straight free lines from it to the outer wall")
        # out on the first good line, in on a line of the same side as far from it as possible
        out = good[0]
        inn = None
        for c in reversed(good):
            if c[1] == out[1] and abs((c[2][0] - out[2][0]) + (c[2][1] - out[2][1])) >= 2:
                inn = c; break
        if inn is None:
            inn = good[-1]
        back = {'^': 'v', 'v': '^', '>': '<', '<': '>'}
        for lst, arrow, ring_cell, outer_cell in ((out[0], out[1], out[2], out[3]), (inn[0], back[inn[1]], inn[2], inn[3])):
            for (x, y) in lst:
                G.road(x, y, arrow)
            if arrow == out[1] and lst is out[0]:
                G.road(*ring_cell, arrow)       # leave the zone ring
            else:
                G.road(*outer_cell, arrow)      # leave the outer ring
    # walkway: the longest free vertical (or horizontal) strip of plain wall not on a road or in a zone
    best = None
    for x in range(2, w - 2):
        y = 2
        while y < h - 2:
            if G.g[y][x] == 'W' and not inzone(x, y):
                y2 = y
                while y2 + 1 < h - 2 and G.g[y2 + 1][x] == 'W' and not inzone(x, y2 + 1): y2 += 1
                if best is None or y2 - y > best[0]: best = (y2 - y, (x, y), (x, y2))
                y = y2 + 1
            else:
                y += 1
    for y in range(2, h - 2):
        x = 2
        while x < w - 2:
            if G.g[y][x] == 'W' and not inzone(x, y):
                x2 = x
                while x2 + 1 < w - 2 and G.g[y][x2 + 1] == 'W' and not inzone(x2 + 1, y): x2 += 1
                if best is None or x2 - x > best[0]: best = (x2 - x, (x, y), (x2, y))
                x = x2 + 1
            else:
                x += 1
    if best is None or best[0] < 2:
        raise Reject("no free strip of 3 cells left for the people walkway: leave a little empty floor")
    (ax, ay), (bx, by) = best[1], best[2]
    for x in range(ax, bx + 1):
        for y in range(ay, by + 1):
            G.set(x, y, 'H')
    walk = [(ax, ay), (bx, by)]
    return G, cells, docks, meta, walk, zones, robots, arms


def run(spec, out=None):
    try:
        G, cells, docks, meta, walk, zones, robots, arms = build(spec)
        ok, reason, st = check(G, robots, arms, docks)
        if not ok:
            raise Reject(reason)
    except Reject as e:
        return {"ok": False, "reason": str(e)}
    name = spec.get("name", "user")
    summary = {"ok": True, "name": name, "w": G.w, "h": G.h, "arms": len(cells), "rack_bays": st["rack_bays"],
               "pockets": st["pockets"], "road_cells": st["road_cells"], "max_robots": st["pockets"],
               "grid_m": 0.75, "size_m": [G.w * 0.75, G.h * 0.75]}
    if out:
        with open(out + ".tmp", "w") as f:
            f.write(f"#! Verra floor '{name}' - generated by brain/tools/floorgen.py from a layout spec\n")
            f.write(f"#! spec {json.dumps(spec, separators=(',', ':'))}\n")
            f.write(f"name {name}\nsize {G.w} {G.h}\n")
            for m in meta: f.write(m + "\n")
            f.write(f"outbound_label {spec.get('outbound_label', 'outbound')}\n")
            for c in cells: f.write("cell %d bin %d %d order %d %d base %d %d\n" % c)
            for z in zones: f.write(f"zone {z['name']} {z['x0']} {z['y0']} {z['x1']} {z['y1']}\n")
            f.write("walk " + " ".join(f"{x} {y}" for x, y in walk) + "\n")
            f.write("grid\n")
            for y in range(G.h - 1, -1, -1): f.write("".join(G.g[y]) + "\n")
        os.replace(out + ".tmp", out)
        summary["file"] = out
    return summary


def main():
    args = sys.argv[1:]
    spec_path = out = None; dry = False
    i = 0
    while i < len(args):
        if args[i] == "--spec": spec_path = args[i + 1]; i += 2
        elif args[i] == "--out": out = args[i + 1]; i += 2
        elif args[i] == "--dry": dry = True; i += 1
        else: print(json.dumps({"ok": False, "reason": f"unknown argument {args[i]}"})); return 2
    if not spec_path:
        print(json.dumps({"ok": False, "reason": "usage: floorgen.py --spec spec.json (--out file.map | --dry)"})); return 2
    try:
        spec = json.load(sys.stdin if spec_path == "-" else open(spec_path))
    except Exception as e:
        print(json.dumps({"ok": False, "reason": f"spec is not valid JSON: {e}"})); return 1
    res = run(spec, None if dry else out)
    print(json.dumps(res))
    return 0 if res["ok"] else 1


if __name__ == "__main__":
    sys.exit(main())
