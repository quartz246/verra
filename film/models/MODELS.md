# Verra models for the browser (exported from the film's Blender scene, Dec 12; owner: Fable)
All files are glTF binary, Z-UP (not converted to Y-up), metres, materials baked as plain PBR colours.
Put them under one three.js group rotated -90 degrees about X (root.rotation.x = -Math.PI/2) and do all placement
in our own Z-up floor coordinates inside that group.

Arm (geometry = verra.h VR_ARM_*; each part is modelled in its own joint frame, links run along local +X):
  arm_base.glb    fixed; origin on the floor under the arm (pedestal + column up to the shoulder height H0=0.55)
  arm_turret.glb  child of YAW joint.      yaw joint at (0,0,H0) in the base frame; rotation.z = q.yaw
  arm_upper.glb   child of SHOULDER joint. at (0,0,0) in the yaw frame;      rotation.y = -q.shoulder
  arm_fore.glb    child of ELBOW joint.    at (L1,0,0) in the shoulder frame; rotation.y = -q.elbow
  arm_wrist.glb   child of WRIST joint.    at (L2,0,0) in the elbow frame;    rotation.y = -q.wrist
  (wrist = -pi/2 - shoulder - elbow, so the cup hangs straight down; the cup tip is at local (L3,0,0).)
  Check: with q from a `cell joints` line, the cup tip must land on that line's tool:[x,y,z] (cell frame).

robot.glb       mobile robot body, origin at its centre on the floor, front = +X, 0.80 x 0.62 x 0.30 m.
tote.glb        tote as carried on a robot: already lifted to z = 0.30 (robot top), interior 0.40 x 0.30 x 0.20.
                For a tote elsewhere, subtract 0.30 from z.
bin.glb         the cell's stock-tote bin as placed in the film: centre at (0.95,-0.05), floor of the bin z = 0.15.
camera_rig.glb  3D camera on its gantry over that bin, same placement (camera body at (0.95,-0.05,1.66)).
Racks, floor, lane markings: draw them in code with instancing (InstancedMesh), they are boxes.
Colours: arm white (0.85,0.86,0.88) with teal accents (0,0.55,0.52); robot body off-white; totes blue (0.05,0.18,0.45).
