# models_v2.py - higher-detail Verra models for the browser. blender -b --factory-startup -P models_v2.py -- <outdir>
import bpy, math, sys, os
OUT = sys.argv[sys.argv.index('--') + 1]
H0, L1, L2, L3 = 0.55, 0.80, 0.70, 0.22

def reset(): bpy.ops.wm.read_factory_settings(use_empty=True)
def mat(name, color, rough=0.45, metal=0.0, emit=None, estr=0.0):
    m = bpy.data.materials.get(name)
    if m: return m
    m = bpy.data.materials.new(name); m.use_nodes = True
    b = m.node_tree.nodes['Principled BSDF']
    b.inputs['Base Color'].default_value = (*color, 1); b.inputs['Roughness'].default_value = rough; b.inputs['Metallic'].default_value = metal
    if emit: b.inputs['Emission Color'].default_value = (*emit, 1); b.inputs['Emission Strength'].default_value = estr
    return m
def M():
    return dict(white=mat('shell_white', (0.90, 0.91, 0.92), 0.32), teal=mat('verra_teal', (0.0, 0.46, 0.42), 0.35),
                dark=mat('rubber_dark', (0.035, 0.04, 0.045), 0.7), steel=mat('steel', (0.62, 0.64, 0.67), 0.28, 1.0),
                graph=mat('graphite', (0.16, 0.17, 0.19), 0.5, 0.3), glow=mat('light_bar', (0.0, 0.9, 0.8), 0.3, 0, (0.0, 1.0, 0.85), 3.0),
                tote=mat('tote_blue', (0.04, 0.16, 0.42), 0.5), label=mat('label_white', (0.93, 0.93, 0.9), 0.6),
                rackup=mat('rack_upright', (0.10, 0.22, 0.45), 0.45, 0.4), rackbeam=mat('rack_beam', (0.85, 0.42, 0.08), 0.45, 0.4),
                deck=mat('rack_deck', (0.55, 0.57, 0.6), 0.5, 0.8), vest=mat('hivis', (0.95, 0.75, 0.0), 0.6, 0, (0.95, 0.7, 0.0), 0.4),
                skin=mat('skin', (0.72, 0.55, 0.44), 0.7), cloth=mat('cloth_navy', (0.07, 0.09, 0.16), 0.8), helmet=mat('helmet', (0.95, 0.95, 0.95), 0.35),
                reflect=mat('reflective', (0.85, 0.85, 0.85), 0.2, 0.9), red=mat('lamp_red', (0.8, 0.05, 0.04), 0.3, 0, (1, 0.1, 0.05), 1.5),
                glass=mat('glass_dark', (0.03, 0.05, 0.07), 0.08, 0.2), truck=mat('truck_teal', (0.0, 0.40, 0.37), 0.35), door=mat('door_grey', (0.75, 0.77, 0.78), 0.5, 0.3))
def box(size, loc, m, bevel=0.0, rot=(0, 0, 0)):
    bpy.ops.mesh.primitive_cube_add(size=1, location=loc, rotation=rot); o = bpy.context.active_object
    o.scale = size; bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    if bevel:
        md = o.modifiers.new('bev', 'BEVEL'); md.width = bevel; md.segments = 3; md.limit_method = 'ANGLE'
    o.data.materials.append(m); return o
def cyl(r, h, loc, m, axis='Z', verts=40, bevel=0.0):
    rot = {'Z': (0, 0, 0), 'Y': (math.pi/2, 0, 0), 'X': (0, math.pi/2, 0)}[axis]
    bpy.ops.mesh.primitive_cylinder_add(radius=r, depth=h, location=loc, vertices=verts, rotation=rot); o = bpy.context.active_object
    bpy.ops.object.shade_smooth()
    if bevel: md = o.modifiers.new('bev', 'BEVEL'); md.width = bevel; md.segments = 2; md.limit_method = 'ANGLE'
    o.data.materials.append(m); return o
def sph(r, loc, m, scale=(1, 1, 1)):
    bpy.ops.mesh.primitive_uv_sphere_add(radius=r, location=loc, segments=28, ring_count=14); o = bpy.context.active_object
    o.scale = scale; bpy.ops.object.shade_smooth(); o.data.materials.append(m); return o
def export(name):
    for o in bpy.context.scene.objects:
        o.select_set(True)
        if o.type == 'MESH':
            bpy.context.view_layer.objects.active = o
            for md in list(o.modifiers): bpy.ops.object.modifier_apply(modifier=md.name)
    bpy.ops.export_scene.gltf(filepath=os.path.join(OUT, name + '.glb'), export_format='GLB', use_selection=True, export_yup=False, export_apply=True)
    tris = sum(len(o.data.loop_triangles) or (o.data.calc_loop_triangles() or len(o.data.loop_triangles)) for o in bpy.context.scene.objects if o.type == 'MESH')
    print('EXPORTED', name, 'tris', tris)

# ---------------- mobile robot: 0.62 x 0.50 x 0.30, origin centre on the floor, front = +X
reset(); m = M()
box((0.62, 0.50, 0.17), (0, 0, 0.165), m['white'], 0.035)
box((0.60, 0.48, 0.06), (0, 0, 0.065), m['graph'], 0.02)
box((0.50, 0.40, 0.012), (0, 0, 0.256), m['graph'], 0.004)                       # top deck
box((0.46, 0.34, 0.03), (0, 0, 0.277), m['steel'], 0.006)                         # lift plate (top at 0.292)
for sx in (-0.19, 0.19):
    for sy in (-0.21, 0.21): cyl(0.045, 0.03, (sx, sy, 0.045), m['dark'], 'Y')    # wheels
box((0.012, 0.36, 0.022), (0.311, 0, 0.19), m['glow'])                            # front light bar
box((0.012, 0.36, 0.014), (-0.311, 0, 0.19), m['red'])                            # rear light
cyl(0.045, 0.035, (0.22, 0, 0.268), m['graph'])                                   # lidar
cyl(0.047, 0.006, (0.22, 0, 0.289), m['glass'])
box((0.10, 0.006, 0.05), (0, 0.251, 0.17), m['teal'])                              # side badge
box((0.10, 0.006, 0.05), (0, -0.251, 0.17), m['teal'])
export('robot')

# ---------------- totes (origin = centre of the INNER floor): stock 0.60 x 0.40 x 0.20, order 0.40 x 0.30 x 0.20
def tote(name, sx, sy, sz, body):
    reset(); m = M(); t = 0.012; b = m[body] if body in m else mat(body, (0.0, 0.46, 0.42), 0.5)
    box((sx + 2*t, sy + 2*t, t), (0, 0, -t/2), b, 0.003)
    for dx, dy, ax, ay in ((0, (sy + t)/2, sx + 2*t, t), (0, -(sy + t)/2, sx + 2*t, t), ((sx + t)/2, 0, t, sy + 2*t), (-(sx + t)/2, 0, t, sy + 2*t)):
        box((ax, ay, sz), (dx, dy, sz/2), b, 0.003)
    for dy in ((sy + 2*t)/2 + 0.008, -((sy + 2*t)/2 + 0.008)):                     # rim + ribs on the long sides
        box((sx + 2*t + 0.02, 0.016, 0.018), (0, dy, sz - 0.009), b, 0.004)
        for k in range(-2, 3): box((0.012, 0.012, sz - 0.03), (k * sx / 5.2, dy - 0.004 * (1 if dy > 0 else -1), (sz - 0.03)/2), b)
    for dx in ((sx + 2*t)/2 + 0.008, -((sx + 2*t)/2 + 0.008)):
        box((0.016, sy + 2*t + 0.02, 0.018), (dx, 0, sz - 0.009), b, 0.004)
        box((0.004, 0.11, 0.06), (dx + 0.006 * (1 if dx > 0 else -1), 0, sz * 0.55), m['label'])     # label plate
    export(name)
tote('tote_stock', 0.60, 0.40, 0.20, 'tote'); tote('tote_order', 0.40, 0.30, 0.20, 'teal')

# ---------------- rack bay: one 0.75 m cell, shelf deck top at z = 0.60 (tote inner floor sits at 0.62)
reset(); m = M()
for sx in (-0.34, 0.34):
    for sy in (-0.34, 0.34): box((0.045, 0.045, 0.95), (sx, sy, 0.475), m['rackup'], 0.004)
for sy in (-0.34, 0.34):
    box((0.68, 0.035, 0.07), (0, sy, 0.565), m['rackbeam'], 0.004); box((0.68, 0.035, 0.05), (0, sy, 0.12), m['rackbeam'], 0.004)
box((0.70, 0.66, 0.012), (0, 0, 0.594), m['deck'])
export('rack_bay')

# ---------------- arm, each part in its joint frame (see MODELS.md); links run along local +X
reset(); m = M()
box((0.46, 0.46, 0.05), (0, 0, 0.025), m['graph'], 0.012); cyl(0.15, H0 - 0.17, (0, 0, 0.05 + (H0 - 0.17)/2), m['white'], bevel=0.01)
cyl(0.165, 0.03, (0, 0, 0.065), m['teal']); box((0.06, 0.10, 0.12), (-0.16, 0, 0.2), m['graph'], 0.008)
export('arm_base')
reset(); m = M()
cyl(0.16, 0.12, (0, 0, -0.06), m['white'], bevel=0.012); cyl(0.165, 0.016, (0, 0, -0.118), m['teal'])
for sy in (-0.115, 0.115): box((0.20, 0.03, 0.22), (0, sy, 0.02), m['white'], 0.02)
export('arm_turret')
reset(); m = M()
cyl(0.11, 0.20, (0, 0, 0), m['white'], 'Y', bevel=0.01); cyl(0.07, 0.25, (0, 0, 0), m['graph'], 'Y'); cyl(0.115, 0.012, (0, 0.126, 0), m['teal'], 'Y'); cyl(0.115, 0.012, (0, -0.126, 0), m['teal'], 'Y')
box((L1, 0.13, 0.15), (L1/2, 0, 0), m['white'], 0.04); box((L1 * 0.5, 0.132, 0.022), (L1/2, 0, 0.0), m['teal'])
box((0.22, 0.10, 0.06), (L1 * 0.35, 0, 0.095), m['graph'], 0.015)
export('arm_upper')
reset(); m = M()
cyl(0.085, 0.17, (0, 0, 0), m['white'], 'Y', bevel=0.008); cyl(0.055, 0.21, (0, 0, 0), m['graph'], 'Y'); cyl(0.09, 0.010, (0, 0.105, 0), m['teal'], 'Y'); cyl(0.09, 0.010, (0, -0.105, 0), m['teal'], 'Y')
box((L2, 0.10, 0.11), (L2/2, 0, 0), m['white'], 0.03); cyl(0.012, L2 * 0.8, (L2/2, 0.058, 0.03), m['dark'], 'X', 12)
export('arm_fore')
reset(); m = M()
cyl(0.06, 0.13, (0, 0, 0), m['white'], 'Y', bevel=0.006); cyl(0.04, 0.16, (0, 0, 0), m['graph'], 'Y')
cyl(0.038, L3 - 0.10, ((L3 - 0.10)/2 + 0.02, 0, 0), m['steel'], 'X'); cyl(0.046, 0.03, (L3 - 0.075, 0, 0), m['teal'], 'X')
export('arm_wrist')
reset(); m = M()                                                                   # suction cup: tip at local (0,0,0), body goes to -X
cyl(0.012, 0.03, (-0.045, 0, 0), m['steel'], 'X', 20)
for k, r in enumerate((0.019, 0.015, 0.021, 0.016, 0.024)): cyl(r, 0.006, (-0.027 + k * 0.006, 0, 0), m['dark'], 'X', 28)
export('tool_cup')
reset(); m = M()                                                                   # finger gripper body; fingers separate so they can open
box((0.05, 0.14, 0.05), (-0.085, 0, 0), m['graph'], 0.008); cyl(0.02, 0.03, (-0.12, 0, 0), m['steel'], 'X', 20)
export('tool_gripper_body')
reset(); m = M()                                                                   # one finger: tip at local x = 0, inner face at y = 0, extends to +Y side
box((0.085, 0.012, 0.022), (-0.0425, 0.006, 0), m['steel'], 0.003); box((0.03, 0.004, 0.022), (-0.016, -0.002, 0), m['dark'])
export('tool_finger')

# ---------------- 3D camera on its gantry (origin = floor point under the camera; camera body at z 1.83)
reset(); m = M()
box((0.06, 0.06, 1.9), (-0.55, -0.45, 0.95), m['steel'], 0.004); box((0.6, 0.05, 0.05), (-0.27, -0.45, 1.88), m['steel'], 0.004); box((0.05, 0.47, 0.05), (0, -0.22, 1.88), m['steel'], 0.004)
box((0.28, 0.09, 0.07), (0, 0, 1.83), m['graph'], 0.01)
for dx in (-0.09, 0.0, 0.09): cyl(0.018, 0.012, (dx, 0, 1.79), m['glass'])
box((0.18, 0.006, 0.006), (0, -0.046, 1.83), m['glow'])
export('camera_rig')

# ---------------- person, 1.75 m, origin between the feet, facing +X
reset(); m = M()
for sy in (-0.09, 0.09):
    cyl(0.065, 0.80, (0, sy, 0.44), m['cloth'], bevel=0.0); box((0.24, 0.10, 0.07), (0.05, sy, 0.035), m['dark'], 0.02)
box((0.22, 0.38, 0.56), (0, 0, 1.12), m['vest'], 0.07)
for z in (0.98, 1.22): box((0.225, 0.385, 0.045), (0, 0, z), m['reflect'])
for sy in (-0.235, 0.235): cyl(0.05, 0.58, (0, sy, 1.10), m['cloth'])
for sy in (-0.235, 0.235): sph(0.05, (0, sy, 0.79), m['skin'])
cyl(0.05, 0.08, (0, 0, 1.44), m['skin']); sph(0.105, (0, 0, 1.57), m['skin'], (1, 0.92, 1.1))
sph(0.125, (0, 0, 1.63), m['helmet'], (1.05, 1.0, 0.62)); box((0.10, 0.20, 0.012), (0.12, 0, 1.60), m['helmet'], 0.004)
export('person')

# ---------------- shipping dock door (origin floor centre, opening faces -Y) and truck (origin floor centre, cab at +Y)
reset(); m = M()
for sx in (-1.25, 1.25): box((0.18, 0.25, 3.0), (sx, 0, 1.5), m['door'], 0.01)
box((2.7, 0.25, 0.35), (0, 0, 3.0), m['door'], 0.01)
for k in range(5): box((2.3, 0.04, 0.18), (0, 0.06, 2.72 - k * 0.2), m['steel'], 0.004)       # rolled-up shutter
box((2.5, 0.5, 0.04), (0, -0.35, 0.02), mat('hazard', (0.95, 0.75, 0.0), 0.6))
export('dock_door')
reset(); m = M()
box((2.5, 6.2, 2.6), (0, 0, 2.25), m['truck'], 0.05); box((2.4, 1.9, 2.1), (0, 4.15, 1.75), m['door'], 0.18); box((2.2, 0.05, 0.8), (0, 5.09, 2.25), m['glass'], 0.02)
box((2.3, 8.2, 0.18), (0, 1.0, 0.85), m['graph'], 0.02)
for sy in (-2.2, -1.2, 3.9):
    for sx in (-1.12, 1.12): cyl(0.5, 0.3, (sx, sy, 0.5), m['dark'], 'X', 32)
export('truck')
