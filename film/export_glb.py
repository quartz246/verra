import bpy, os, sys
OUT = sys.argv[sys.argv.index('--')+1]
sc = bpy.context.scene; sc.frame_set(1)
D = bpy.data.objects
groups = {
 'arm_base':   ['pedestal', 'column'],
 'arm_turret': ['turret'],
 'arm_upper':  ['sh_hub', 'sh_cap', 'upper', 'upper_stripe'],
 'arm_fore':   ['el_hub', 'el_cap', 'fore'],
 'arm_wrist':  ['wr_hub', 'wr_link', 'cup_body', 'cup', 'cup_led'],
 'robot':      ['amrA_body', 'amrA_skirt', 'amrA_strip', 'amrA_lidar'],
 'tote':       [o.name for o in D if o.name.startswith('amrA_tfloor') or o.name.startswith('amrA_twall')],
 'bin':        [o.name for o in D if o.name.startswith('bin_floor') or o.name.startswith('bin_wall')],
 'camera_rig': [o.name for o in D if o.name.startswith('cam_') or o.name == 'cam3d' or o.name.startswith('lens')],
}
for o in D:
    if o.animation_data: o.animation_data_clear()
for g, names in groups.items():
    bpy.ops.object.select_all(action='DESELECT')
    objs = [D[n] for n in names if n in D]
    for o in objs:
        o.parent = None                      # local coords become world coords: the part sits in its joint frame
        o.matrix_parent_inverse.identity()
        o.select_set(True)
    bpy.context.view_layer.objects.active = objs[0]
    bpy.ops.export_scene.gltf(filepath=os.path.join(OUT, g + '.glb'), export_format='GLB', use_selection=True,
                              export_yup=False, export_apply=True)
    print('EXPORTED', g, len(objs))
