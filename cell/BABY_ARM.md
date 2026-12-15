# The cell's arm: the QNX Baby Robot Arm chain, scaled up

Our picking cell uses the joint chain of the **QNX Baby Robot Arm**
(https://github.com/qnx/Baby-Robot-Arm-with-Gamepad-Control, Apache-2.0, read at commit a040eff of 2026-12-08),
made bigger and adapted to tote picking. We re-implemented what we needed; no file of that repository is copied into
ours, and none of its 3D model files are used (its mechanical design is credited there to a third party).

## What we read (file and line in that repository)
| item | value | where |
|---|---|---|
| joints | base yaw, shoulder pitch, elbow pitch, wrist pitch, wrist roll, gripper | `src/arm_controller/src/arm_control.py` l.25-31 (JointNum), l.53-60 |
| servo channels | 0 base, 1 shoulder, 2 elbow, 3 wrist pitch, 4 wrist roll, 5 gripper | `arm_control.py` l.57-58 ("Swapped"), README l.244 |
| base yaw axis | vertical, 0.056 m above the base plate; limit +-2.356 rad (+-135 deg) | `src/ik_solver/config/arm5dof.urdf` l.142-148 |
| shoulder axis | 0.0403 m above the yaw axis (0.0963 above the plate), 0.0139 m behind it, 0.004 m aside; limit +-2.356 | `arm5dof.urdf` l.149-155 |
| upper arm | 0.120 m shoulder -> elbow | `arm5dof.urdf` l.157 |
| elbow limit | 0 .. +2.356 rad (folds one way, at most 135 deg) | `arm5dof.urdf` l.161 |
| forearm | 0.0898 m elbow -> wrist, offsets 0.0075 / 0.0053 m (0.0901 m in the arm's plane) | `arm5dof.urdf` l.164 (dof_joint04, modelled as fixed, limit +-1.5708) |
| wrist -> gripper joint | 0.028 m along, 0.014 m offset; limit +-1.5708 | `arm5dof.urdf` l.171-175 (Revolute_1) |
| IK in their stack | base, shoulder, elbow only, position-only (KDL LMA, weights 1,1,1,0,0,0) to link Arm_03_1 | `src/ik_solver/src/ik_solver_node.cpp` l.38, l.212-215 |
| servo angle span | 270 deg (base, shoulder, elbow), 180 deg (wrist pitch, wrist roll, gripper); 50% = 0 rad | `arm_control.py` l.72-79, l.238-260 |
| PWM | PCA9685 at 50 Hz, I2C address 0x40; per servo off-count 602-1012 (gripper 620-930), written as on=500, off=count | `arm_control.py` l.63-70, l.159-160, l.333-339; `PCA9685.py` l.30, l.87-123 |
| smoothing | current += 0.075 x (target - current) each 50 Hz tick | `arm_control.py` l.50, l.98-104, `arm_controller_node.py` smoothing_loop |
| desk clearance windows | percent [base 25-75, shoulder 0-50, elbow 50-100, pitch 0-100, roll 0-100, gripper 15-65] | `target_scripts/start_robot.sh` l.57-60 |

Their README (l.144-145) lists channel 3 as wrist roll and channel 4 as wrist pitch; their code and README l.244 say
channel 3 pitch, channel 4 roll. **We follow the code.** The URDF models the forearm-axis joint as fixed and the last
revolute joint as the gripper joint; their IK uses only the first three joints.

## Our scaled arm (cell/src/arm.c)
Scale factor **6.25** on every length, same proportions:

| quantity | baby arm | ours (x6.25) |
|---|---|---|
| shoulder axis above the base plate | 0.0963 m | 0.602 m |
| shoulder axis behind the yaw axis | 0.0139 m | 0.087 m |
| upper arm | 0.120 m | 0.750 m |
| forearm (elbow -> wrist pitch) | 0.0901 m | 0.563 m |

Joint limits: the URDF's (yaw +-135 deg, shoulder +-135 deg, elbow 0..135 deg, wrist +-90 deg), with 2 deg kept clear
of each. The base faces the docks; yaw is measured in the cell frame (the yaw limit is +-135 deg around facing -y).

Why 6.25 and not smaller: the elbow folds at most 135 deg, so the arm cannot bend in to the near corner of the stock
tote, and at 3.5-4x it cannot reach the far corner. With the docks 0.70 m from the base (contract v2.2) every pose the
cell uses (the whole stock tote from its floor to lift height, the order slots, home, the tool rack) is inside every
joint limit with the 2 deg margin (reach study in our notes; checked again in the evaluation below).

**Our adaptations (not part of the baby arm):**
- a quick-change tool flange that carries the tool at 90 deg to the wrist, so the +-90 deg wrist pitch can hold the tool
  straight down over the whole tote; 0.25 m from the wrist-pitch axis to the tool tip;
- the suction cup as a second tool on that flange (the two-finger gripper is the baby arm's own joint 6);
- the tool rack at (0.00, -0.45, 0.50) in the cell frame, between the docks, inside the base's yaw window;
- our 1 kHz arm loop (theirs is 50 Hz), our pick logic, and our minimum-jerk path timing (joint rate <= 2.5 rad/s).

Finger yaw comes from wrist roll (+-90 deg covers every grip because the fingers are symmetric); the gripper opening is
joint 6. Telemetry `cell joints` "q": [yaw, shoulder, elbow, wrist pitch, wrist roll (rad), gripper opening (m)].
Our angle convention: shoulder = lean from vertical toward the target, elbow = fold, wrist pitch = 0 when the forearm is
horizontal. Mapping to their servo radians for the output path below: base = yaw - (-pi/2), shoulder = -shoulder,
elbow = +elbow, wrist pitch = pitch, wrist roll = roll.

## Floor-safety rule for the swing (ours)
Robots drive under the outer part of the arm's 1.3 m swing (exit rows and queue cells 1.3-1.5 m from the base). Rule:
any point of the arm (elbow, wrist, tool tip) more than 1.0 m from the base axis must be over the arm's own dock zones
(the two tote footprints + 25 mm) or higher than 0.75 m (a carried tote's top is 0.52 m). Every planned path is sampled
(20 points per segment, along the joint-space or straight-line path the loop will follow) and a path that breaks the rule
is refused before the arm moves. `cell pick` carries the counters: "swing_viol" (paths refused by this rule),
"run_fail" (paths refused for an unreachable point) and "reach_lost" (targets the previous arm reached that this one
cannot); all must stay 0 in normal picking.

## Servo output (off by default, not tested on hardware)
`vr_cell --servo-out [dry]` maps the six joints to PCA9685 pulses the same way their arm_control does (angle -> percent of
the servo span -> off-count between the per-servo limits, channels 0-5, 50 Hz, on=500) and writes them over QNX I2C, or
with `dry` prints them. We have no arm: **this path has not been tested on hardware.** Our own implementation in
src/servo_out.c; no code copied.

## Measured
See "New arm evaluation" in cell/README.md (simulated world, Linux build): pick rates against the previous arm, and the
reach counters (paths refused for an unreachable point, which must be 0).
