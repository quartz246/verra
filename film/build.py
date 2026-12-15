# build.py - builds the Verra warehouse in Blender from film data (extract.py) and animates it from the run log.
#   blender -b --factory-startup -P build.py -- film.json out.blend
# Robots, arms, totes and items move exactly as the run log says; nothing is keyframed by hand.
import bpy, bmesh, json, math, sys, os
from mathutils import Vector, Matrix

argv = sys.argv[sys.argv.index('--') + 1:]
D = json.load(open(argv[0])); OUTB = argv[1]
FPS = D['fps']; NF = D['frames']; META = D['meta']; ROWS = D['rows']
G = (META.get('fixed') or {}).get('grid_m', 0.75)
W, H = META['w'], META['h']
H0, L1, L2, L3 = 0.55, 0.80, 0.70, 0.22
ROBOT_H = 0.30
TOTE = D['world'].get('tote', [0.6, 0.4, 0.2]); OTOTE = D['world'].get('order_tote', [0.4, 0.3, 0.2])
RACK_H = 0.62

bpy.ops.wm.read_factory_settings(use_empty=True)
sc = bpy.context.scene; sc.render.fps = FPS; sc.frame_start = 1; sc.frame_end = NF
PREF = bpy.context.preferences.edit; PREF.keyframe_new_interpolation_type = 'LINEAR'

def mat(name, color, rough=0.5, metal=0.0, emit=None, estr=0.0, alpha=1.0):
    m = bpy.data.materials.get(name)
    if m: return m
    m = bpy.data.materials.new(name); m.use_nodes = True
    b = m.node_tree.nodes['Principled BSDF']
    b.inputs['Base Color'].default_value = (*color, 1); b.inputs['Roughness'].default_value = rough
    b.inputs['Metallic'].default_value = metal
    if emit: b.inputs['Emission Color'].default_value = (*emit, 1); b.inputs['Emission Strength'].default_value = estr
    return m

M = dict(arm=mat('arm_white', (0.85, 0.86, 0.88), 0.35), accent=mat('teal', (0.0, 0.46, 0.42), 0.35),
         dark=mat('dark', (0.05, 0.055, 0.06), 0.45), steel=mat('steel', (0.6, 0.62, 0.65), 0.3, 1.0),
         rack=mat('rack', (0.23, 0.27, 0.33), 0.6), wall=mat('wall', (0.78, 0.80, 0.80), 0.8),
         tote=mat('tote_blue', (0.05, 0.18, 0.45), 0.55), otote=mat('tote_teal', (0.0, 0.50, 0.45), 0.5),
         amr=mat('amr', (0.93, 0.93, 0.91), 0.4), glow=mat('glow', (0, 0.9, 0.8), 0.4, 0, (0.0, 1.0, 0.85), 4.0),
         cup=mat('cup', (0.06, 0.06, 0.06), 0.8), lamp=mat('lamp', (1, 1, 1), 0.5, 0, (1, 0.97, 0.92), 10.0),
         truck=mat('truck', (0.0, 0.46, 0.42), 0.4), cab=mat('cab', (0.9, 0.9, 0.9), 0.4),
         park=mat('park', (0.74, 0.86, 0.80), 0.8), zone_s=mat('zone_s', (0.80, 0.84, 0.90), 0.9),
         zone_p=mat('zone_p', (0.80, 0.90, 0.87), 0.9), zone_x=mat('zone_x', (0.92, 0.88, 0.78), 0.9),
         paint=mat('paint', (0.33, 0.38, 0.37), 0.9), belt=mat('belt', (0.15, 0.16, 0.17), 0.7))
fm = bpy.data.materials.new('floor'); fm.use_nodes = True
nt = fm.node_tree; bsdf = nt.nodes['Principled BSDF']
noise = nt.nodes.new('ShaderNodeTexNoise'); noise.inputs['Scale'].default_value = 1.5
ramp = nt.nodes.new('ShaderNodeValToRGB')
ramp.color_ramp.elements[0].color = (0.60, 0.61, 0.61, 1); ramp.color_ramp.elements[1].color = (0.70, 0.71, 0.71, 1)
nt.links.new(noise.outputs['Fac'], ramp.inputs['Fac']); nt.links.new(ramp.outputs['Color'], bsdf.inputs['Base Color'])
bsdf.inputs['Roughness'].default_value = 0.6

def link(o): sc.collection.objects.link(o); return o
def box(name, size, loc, m, bevel=0.0, parent=None):
    bpy.ops.mesh.primitive_cube_add(size=1, location=loc); o = bpy.context.active_object; o.name = name
    o.scale = size; bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    if bevel: md = o.modifiers.new('bev', 'BEVEL'); md.width = bevel; md.segments = 2
    o.data.materials.append(m)
    if parent: o.parent = parent
    return o
def cyl(name, r, h, loc, m, axis='Z', parent=None):
    bpy.ops.mesh.primitive_cylinder_add(radius=r, depth=h, location=loc, vertices=28); o = bpy.context.active_object; o.name = name
    if axis == 'Y': o.rotation_euler = (math.pi/2, 0, 0)
    if axis == 'X': o.rotation_euler = (0, math.pi/2, 0)
    bpy.ops.object.transform_apply(location=False, rotation=True, scale=False); bpy.ops.object.shade_smooth()
    o.data.materials.append(m)
    if parent: o.parent = parent
    return o
def empty(name, loc=(0, 0, 0), parent=None):
    o = bpy.data.objects.new(name, None); link(o); o.location = loc
    if parent: o.parent = parent
    return o
def boxes_mesh(name, items, m):
    """one mesh made of many boxes: items = [(cx,cy,cz,sx,sy,sz)]"""
    bm = bmesh.new()
    for cx, cy, cz, sx, sy, sz in items:
        r = bmesh.ops.create_cube(bm, size=1.0)
        bmesh.ops.scale(bm, vec=(sx, sy, sz), verts=r['verts']); bmesh.ops.translate(bm, vec=(cx, cy, cz), verts=r['verts'])
    me = bpy.data.meshes.new(name); bm.to_mesh(me); bm.free(); o = link(bpy.data.objects.new(name, me)); me.materials.append(m)
    return o
def tote_boxes(cx, cy, cz, size, yaw=0.0):
    """open box (floor + 4 walls) as box tuples; cz = inner floor height"""
    sx, sy, sz = size; t = 0.015; out = [(cx, cy, cz - t/2, sx + 2*t, sy + 2*t, t)]
    for dx, dy, ax, ay in ((0, (sy + t)/2, sx + 2*t, t), (0, -(sy + t)/2, sx + 2*t, t), ((sx + t)/2, 0, t, sy + 2*t), (-(sx + t)/2, 0, t, sy + 2*t)):
        out.append((cx + dx, cy + dy, cz + sz/2, ax, ay, sz))
    return out

# ------------------------------------------------------------------ floor, walls, racks, zones
bpy.ops.mesh.primitive_plane_add(size=1, location=(W*G/2, H*G/2, 0)); fl = bpy.context.active_object; fl.scale = (W*G + 30, H*G + 30, 1); fl.data.materials.append(fm)
walls, racks = [], []
rackcells = set()
for j, row in enumerate(ROWS):
    for i, ch in enumerate(row):
        x, y = (i + 0.5) * G, (j + 0.5) * G
        if ch == 'W':
            edge = i in (0, W - 1) or j in (0, H - 1)
            walls.append((x, y, 0.6 if edge else 0.09, G, G, 1.2 if edge else 0.18))
        elif ch == '#':
            racks.append((x, y, RACK_H/2, G*0.92, G*0.92, RACK_H)); rackcells.add((i, j))
if walls: boxes_mesh('walls', walls, M['wall'])
if racks: boxes_mesh('racks', racks, M['rack'])
zmat = {'storage': M['zone_s'], 'picking': M['zone_p'], 'shipping': M['zone_x'], 'parking': M['park']}
for z in D['zones']:
    if z['name'] in zmat:
        box('zone_' + z['name'], (z['x1'] - z['x0'], z['y1'] - z['y0'], 0.004), ((z['x0'] + z['x1'])/2, (z['y0'] + z['y1'])/2, 0.002), zmat[z['name']])
    if z['name'] in ('storage', 'picking', 'shipping'):
        bpy.ops.object.text_add(location=(z['x0'] + 0.4, z['y0'] - 0.1 if z['name'] != 'shipping' else z['y0'] + 0.3, 0.012))
        t = bpy.context.active_object; t.data.body = z['name'].upper(); t.data.size = 1.0; t.data.materials.append(M['paint'])
# lights in the roof
for x in range(0, int(W*G) + 1, 6):
    for y in range(0, int(H*G) + 1, 6):
        box('light', (2.4, 0.16, 0.05), (x + 1, y + 1, 9.0), M['lamp'])
# shipping: dock + truck beyond the wall, problem shelf
OBX, OBY = META['outbound']
box('ship_dock', (1.6, 1.2, 0.05), (OBX, OBY, 0.025), M['belt'])
box('belt', (0.8, (H*G - OBY) + 2.0, 0.28), (OBX, OBY + ((H*G - OBY) + 2.0)/2, 0.14), M['belt'])
box('truck_box', (2.6, 6.0, 2.6), (OBX, H*G + 5.2, 1.7), M['truck'], bevel=0.05)
box('truck_cab', (2.4, 1.8, 2.0), (OBX, H*G + 9.3, 1.3), M['cab'], bevel=0.15)
if META.get('manual'):
    mx, my = META['manual']; box('problem_shelf', (1.4, 0.7, 0.9), (mx, my + 0.6, 0.45), M['steel'], bevel=0.02)

# ------------------------------------------------------------------ robots
def make_robot(name):
    root = empty(name)
    box(name + '_body', (0.70, 0.55, ROBOT_H - 0.05), (0, 0, 0.05 + (ROBOT_H - 0.05)/2), M['amr'], bevel=0.04, parent=root)
    box(name + '_skirt', (0.72, 0.57, 0.06), (0, 0, 0.04), M['dark'], bevel=0.02, parent=root)
    box(name + '_strip', (0.02, 0.44, 0.022), (0.355, 0, 0.19), M['glow'], parent=root)
    return root
robots = {}
for rid, fr in D['robots'].items():
    r = make_robot('robot%s' % rid); robots[int(rid)] = r
    for f, (x, y, h, st, tt) in enumerate(fr):
        r.location = (x, y, 0); r.rotation_euler = (0, 0, h)
        r.keyframe_insert('location', frame=f + 1); r.keyframe_insert('rotation_euler', frame=f + 1)

# ------------------------------------------------------------------ arms
cells = {c['id']: c for c in META['cells']}
arms = {}
def make_arm(cid, base):
    root = empty('arm%d' % cid, (base[0], base[1], 0))
    box('ped%d' % cid, (0.42, 0.42, 0.08), (0, 0, 0.04), M['dark'], bevel=0.01, parent=root)
    cyl('col%d' % cid, 0.16, H0 - 0.13, (0, 0, 0.08 + (H0 - 0.13)/2), M['arm'], parent=root)
    yaw = empty('yaw%d' % cid, (0, 0, H0), root); cyl('tur%d' % cid, 0.17, 0.10, (0, 0, -0.04), M['accent'], parent=yaw)
    sh = empty('sh%d' % cid, (0, 0, 0), yaw); cyl('shh%d' % cid, 0.13, 0.26, (0, 0, 0), M['arm'], axis='Y', parent=sh)
    box('up%d' % cid, (L1, 0.15, 0.17), (L1/2, 0, 0), M['arm'], bevel=0.035, parent=sh)
    box('ups%d' % cid, (L1*0.55, 0.152, 0.03), (L1/2, 0, 0), M['accent'], parent=sh)
    el = empty('el%d' % cid, (L1, 0, 0), sh); cyl('elh%d' % cid, 0.10, 0.22, (0, 0, 0), M['arm'], axis='Y', parent=el)
    box('fo%d' % cid, (L2, 0.11, 0.12), (L2/2, 0, 0), M['arm'], bevel=0.03, parent=el)
    wr = empty('wr%d' % cid, (L2, 0, 0), el); cyl('wrh%d' % cid, 0.065, 0.16, (0, 0, 0), M['arm'], axis='Y', parent=wr)
    cyl('wl%d' % cid, 0.04, L3 - 0.06, ((L3 - 0.06)/2, 0, 0), M['steel'], axis='X', parent=wr)
    cupo = cyl('cup%d' % cid, 0.026, 0.05, (L3 - 0.025, 0, 0), M['cup'], axis='X', parent=wr)
    f1 = box('fg1_%d' % cid, (0.09, 0.02, 0.012), (L3 - 0.045, 0, 0.04), M['dark'], parent=wr)
    f2 = box('fg2_%d' % cid, (0.09, 0.02, 0.012), (L3 - 0.045, 0, -0.04), M['dark'], parent=wr)
    # 3D camera over the bin dock
    bx, by = cells[cid]['bin'][0] - base[0], cells[cid]['bin'][1] - base[1]
    box('post%d' % cid, (0.06, 0.06, 1.9), (bx - 0.55, by - 0.45, 0.95), M['steel'], parent=root)
    box('boom%d' % cid, (0.6, 0.05, 0.05), (bx - 0.27, by - 0.45, 1.88), M['steel'], parent=root)
    box('boom2_%d' % cid, (0.05, 0.47, 0.05), (bx, by - 0.22, 1.88), M['steel'], parent=root)
    box('cam%d' % cid, (0.26, 0.09, 0.07), (bx, by, 1.83), M['dark'], bevel=0.008, parent=root)
    return dict(root=root, yaw=yaw, sh=sh, el=el, wr=wr, cup=cupo, fingers=(f1, f2), base=base)
def fk(q):
    y, a, b, c = q; r = L1*math.cos(a) + L2*math.cos(a + b)
    return Vector((r*math.cos(y), r*math.sin(y), H0 + L1*math.sin(a) + L2*math.sin(a + b) - L3))
for cid, c in cells.items(): arms[cid] = make_arm(cid, c['base'])
tool_w = {}                                    # cell -> [world tool pos per frame], yaw per frame
for cid_s, fr in D['arms'].items():
    cid = int(cid_s); A = arms.get(cid)
    if not A: continue
    tw = []
    for f, (q, grip, eff) in enumerate(fr):
        A['yaw'].rotation_euler = (0, 0, q[0]); A['sh'].rotation_euler = (0, -q[1], 0)
        A['el'].rotation_euler = (0, -q[2], 0); A['wr'].rotation_euler = (0, -q[3], 0)
        for o in (A['yaw'], A['sh'], A['el'], A['wr']): o.keyframe_insert('rotation_euler', frame=f + 1)
        fing = eff == 'fingers'
        for o in A['fingers']: o.hide_render = not fing; o.keyframe_insert('hide_render', frame=f + 1)
        A['cup'].hide_render = fing; A['cup'].keyframe_insert('hide_render', frame=f + 1)
        p = fk(q); tw.append((A['base'][0] + p.x, A['base'][1] + p.y, p.z, q[0]))
    tool_w[cid] = tw

# ------------------------------------------------------------------ totes
tote_state = {int(k): v for k, v in D['tote0'].items()}       # id -> [x, y, where, sku]
changes = {}
for f, tid, x, y, wh, sku in D['tote_ev']: changes.setdefault(tid, []).append((f, [x, y, wh, sku]))
moving = set(changes) | {t for t, s in tote_state.items() if s[2] != 0}
static = [(s[0], s[1], t) for t, s in tote_state.items() if t not in moving and s[2] == 0]
tb = []
for x, y, t in static: tb += tote_boxes(x, y, RACK_H + 0.02, TOTE if t < 5000 else OTOTE)
if tb: boxes_mesh('rack_totes', tb, M['tote'])
def tote_target(state, f):
    """world pose (x, y, z_inner_floor, yaw) of a tote in a reported state at frame f"""
    x, y, wh, sku = state
    if wh == 1:
        fr = D['robots'].get(str(int(x)))
        if fr: r = fr[min(f, len(fr) - 1)]; return (r[0], r[1], ROBOT_H + 0.02, r[2])
        return None
    if wh == 0: return (x, y, RACK_H + 0.02, 0.0)
    if wh in (2, 3): return (x, y, ROBOT_H + 0.02, 0.0)
    if wh == 5: return (x, y, 0.32, math.pi/2)
    return (x, y, 0.30, 0.0)
tote_pose = {}                                  # id -> [pose per frame]
tote_obj = {}
for tid in sorted(moving):
    size = TOTE if tid < 5000 else OTOTE
    o = boxes_mesh('tote%d' % tid, tote_boxes(0, 0, 0, size), M['tote'] if tid < 5000 else M['otote']); tote_obj[tid] = o
    st = tote_state.get(tid); ch = changes.get(tid, []); ci = 0; poses = []; prev = None; blend_from = None; blend_f = 0
    for f in range(NF):
        while ci < len(ch) and ch[ci][0] <= f:
            if prev is not None: blend_from = prev; blend_f = f
            st = ch[ci][1]; ci += 1
        tgt = tote_target(st, f) if st else None
        if tgt is None: tgt = prev or (0, 0, -5, 0)
        if blend_from is not None and f - blend_f < 18:          # slide between states over 0.6 s
            u = (f - blend_f) / 18.0; u = u*u*(3 - 2*u)
            lift = 0.12 * math.sin(math.pi * u)
            tgt2 = (blend_from[0] + (tgt[0] - blend_from[0])*u, blend_from[1] + (tgt[1] - blend_from[1])*u,
                    blend_from[2] + (tgt[2] - blend_from[2])*u + lift, blend_from[3] + (tgt[3] - blend_from[3])*u)
            poses.append(tgt2)
        else:
            blend_from = None; poses.append(tgt)
        prev = tgt
        o.location = poses[-1][:3]; o.rotation_euler = (0, 0, poses[-1][3])
        o.keyframe_insert('location', frame=f + 1); o.keyframe_insert('rotation_euler', frame=f + 1)
    tote_pose[tid] = poses

# ------------------------------------------------------------------ items
KCOL = {}
PAL = [(0.55, 0.38, 0.22), (0.75, 0.10, 0.08), (0.10, 0.30, 0.75), (0.92, 0.68, 0.08), (0.12, 0.52, 0.22), (0.85, 0.86, 0.84), (0.42, 0.18, 0.60), (0.80, 0.45, 0.15)]
def kmat(kind):
    if kind not in KCOL: KCOL[kind] = mat('item_' + kind, PAL[len(KCOL) % len(PAL)], 0.5)
    return KCOL[kind]
item_obj = {}; item_home = {}                   # id -> object ; id -> (tote, rel pose)
def ensure_item(it, tote):
    iid, kind, x, y, z, rz, sx, sy, sz = it[:9]
    if iid not in item_obj:
        cylk = any(s in kind for s in ('can', 'bottle', 'jar', 'tin', 'shaft', 'coil', 'tube'))
        if cylk and abs(sx - sy) < 0.02 and sz >= sx: o = cyl('item%d' % iid, sx/2, sz, (0, 0, 0), kmat(kind))
        else: o = box('item%d' % iid, (sx, sy, sz), (0, 0, 0), kmat(kind), bevel=0.004)
        o.location = (0, 0, -5); item_obj[iid] = o; o['h'] = sz
    item_home[iid] = (tote, (x, y, z + sz/2, rz))
for tote_s, (sku, items) in D['bins0'].items():
    if int(tote_s) in moving:
        for it in items: ensure_item(it, int(tote_s))
bin_ev = sorted(D['bins'], key=lambda b: b[0])
att = {}; rel = {}
for e in D['events']:
    if e.get('k') == 'attach': att[e['item']] = (e['f'], e['cell'])
    elif e.get('k') == 'release': rel[e['item']] = (e['f'], e['cell'], e.get('tote'), e.get('slot', 0))
first_seen = {}
for f, tote, sku, items in bin_ev:
    if tote in moving:
        for it in items:
            if it[0] not in item_obj: first_seen[it[0]] = f
            if it[0] not in att or f < att[it[0]][0]: ensure_item(it, tote)
            elif it[0] in rel and f >= rel[it[0]][0]: ensure_item(it, tote)      # now listed in the order tote
def slot_offset(slot):
    return (((slot % 3) - 1) * 0.12, ((slot // 3) - 0.5) * 0.12)
for iid, o in item_obj.items():
    a = att.get(iid); r = rel.get(iid); home_tote, hp = item_home[iid]
    for f in range(NF):
        pos = None; yaw = 0.0
        if a and r and a[0] <= f < r[0] and a[1] in tool_w:                          # in the gripper
            tw = tool_w[a[1]][min(f, len(tool_w[a[1]]) - 1)]; pos = (tw[0], tw[1], tw[2] - o['h']/2); yaw = tw[3]
        elif a and f >= a[0] and not r and a[1] in tool_w:
            tw = tool_w[a[1]][min(f, len(tool_w[a[1]]) - 1)]; pos = (tw[0], tw[1], tw[2] - o['h']/2); yaw = tw[3]
        elif r and f >= r[0] and r[2] in tote_pose:                                   # in the order tote
            tp = tote_pose[r[2]][f]; dx, dy = slot_offset(r[3] or 0); c, s = math.cos(tp[3]), math.sin(tp[3])
            pos = (tp[0] + dx*c - dy*s, tp[1] + dx*s + dy*c, tp[2] + o['h']/2); yaw = tp[3]
        elif home_tote in tote_pose and f >= first_seen.get(iid, 0) and not (a and f >= a[0]):   # in its stock tote
            tp = tote_pose[home_tote][f]; c, s = math.cos(tp[3]), math.sin(tp[3])
            pos = (tp[0] + hp[0]*c - hp[1]*s, tp[1] + hp[0]*s + hp[1]*c, tp[2] + hp[2]); yaw = tp[3] + hp[3]
        if pos is None: pos = (0, 0, -5)
        o.location = pos; o.rotation_euler = (0, 0, yaw)
        o.keyframe_insert('location', frame=f + 1); o.keyframe_insert('rotation_euler', frame=f + 1)

json.dump(dict(frames=NF, robots=len(robots), arms=len(arms), moving_totes=len(moving), items=len(item_obj), w_m=W*G, h_m=H*G,
               cells={k: v for k, v in cells.items()}, outbound=[OBX, OBY]), open(OUTB.replace('.blend', '_info.json'), 'w'))
bpy.ops.wm.save_as_mainfile(filepath=OUTB)
print('BUILD DONE frames', NF, 'robots', len(robots), 'moving totes', len(moving), 'items', len(item_obj))
