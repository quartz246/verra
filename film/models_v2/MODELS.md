# Verra models v2 (Dec 13; owner: Fable). Made with models_v2.py; check.png shows them assembled.
All glTF binary, Z-UP (not converted), metres, plain PBR materials (names stable: shell_white, verra_teal, rubber_dark,
steel, graphite, light_bar (emissive), lamp_red (emissive), tote_blue, label_white, rack_upright, rack_beam, rack_deck,
hivis (emissive low), reflective, skin, cloth_navy, helmet, glass_dark, truck_teal, door_grey, hazard). Put everything
under one group rotated -90 deg about X, place in our Z-up floor coordinates. Re-tint materials by name if you want.

robot.glb        0.62 x 0.50 x 0.30 m, origin centre on the floor, front = +X (teal light bar in front, red at the
                 rear), wheels, lidar, lift plate; the plate top is at z = 0.292: a carried tote's inner floor = 0.32.
tote_stock.glb   interior 0.60 x 0.40 x 0.20; origin = centre of the INNER floor; long side along local X.
tote_order.glb   interior 0.40 x 0.30 x 0.20; same origin rule; teal.
                 On a robot: tote origin at (robot x, y, 0.32), long side along the robot's travel direction.
                 In a rack: tote origin at (bay centre, 0.62).
rack_bay.glb     one 0.75 m bay: uprights 0.95 m, beams, deck top at z = 0.594. Origin = bay centre on the floor.
                 Instance it per rack cell.
Arm (geometry = verra.h VR_ARM_*: H0 0.55, L1 0.80, L2 0.70, L3 0.22). Each part is modelled in its joint frame:
  arm_base.glb     fixed, origin on the floor under the arm.
  arm_turret.glb   child of YAW joint at (0,0,H0) in the base frame; rotation.z = q.yaw
  arm_upper.glb    child of SHOULDER joint at (0,0,0) in the yaw frame; rotation.y = -q.shoulder; link runs along +X
  arm_fore.glb     child of ELBOW joint at (L1,0,0) in the shoulder frame; rotation.y = -q.elbow
  arm_wrist.glb    child of WRIST joint at (L2,0,0) in the elbow frame; rotation.y = -q.wrist
  tool_cup.glb             suction cup, child of the wrist at (L3,0,0): its TIP is at local (0,0,0), body toward -X.
                           Squash its bellows (scale x 0.7 about the tip) while pressed on an item.
  tool_gripper_body.glb    finger gripper body, same mount point (L3,0,0); use instead of the cup when tool = fingers
  tool_finger.glb          one finger: tip at local x = 0, inner face at y = 0, body toward +Y. Use two: one as is at
                           y = +open/2, one mirrored (scale y = -1) at y = -open/2, both children of the wrist at
                           (L3,0,0), rotated about local X by the grasp yaw minus the arm yaw.
camera_rig.glb   3D camera on its gantry; origin = the floor point under the camera = the arm's bin dock centre.
person.glb       1.75 m figure, hi-vis vest with reflective bands, helmet; origin between the feet, facing +X.
dock_door.glb    shipping door frame 2.5 m wide; origin floor centre, opening faces -Y (floor side); put it in the wall.
truck.glb        box truck; origin floor centre, cab toward +Y; park it outside behind the door.
