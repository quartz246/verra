/* SPDX-License-Identifier: MIT
 * verra.h - contract v2.0 in code. Owner: Fable (session awsmsp). Do not edit; ask for changes.
 * See ../CONTRACT.md for telemetry, commands and ports.
 */
#ifndef VERRA_H
#define VERRA_H
#include <stdint.h>

#define VR_NAME        "verra/brain"     /* name_attach / name_open */
#define VR_MAX_ROBOTS  256
#define VR_MAX_CELLS   8
#define VR_CELL_M      0.75f             /* one grid cell, metres (v2.0: was 0.5; a 0.60 m tote and a 0.70 m robot must fit one cell) */
#define VR_ROBOT_HZ    100
#define VR_ARM_HZ      1000
#define VR_PERSON_STOP_M 1.5f            /* robots inside this radius of the human must be stopped */
#define VR_HELP_TIMEOUT_S 20
#define VR_SKUS        24                /* SKUs 0..23; each stock tote holds one SKU (world maps SKU -> object kind) */

/* arm geometry, metres (v1.1). Joints q = {yaw, shoulder, elbow, wrist} radians: yaw about z at the cell base;
 * shoulder = elevation of the upper arm above horizontal; elbow and wrist are relative to the previous link;
 * the cup always hangs straight down. Forward kinematics, cell frame (base at 0,0, floor z = 0):
 *   r = L1*cos(sh) + L2*cos(sh+el);  tool = { r*cos(yaw), r*sin(yaw), H0 + L1*sin(sh) + L2*sin(sh+el) - L3 } */
#define VR_ARM_H0 0.55f
#define VR_ARM_L1 0.80f
#define VR_ARM_L2 0.70f
#define VR_ARM_L3 0.22f
/* ---- contract v2.2 (Dec 13): the arm has the joint layout of the QNX Baby Robot Arm (github.com/qnx/Baby-Robot-Arm-with-Gamepad-Control,
 * Apache-2.0), scaled 6.25x, driven by our own control software. Joint order: base yaw, shoulder pitch, elbow pitch, wrist pitch,
 * wrist roll (rad), gripper opening (m). The values below are the ones in cell/src/arm.c; cell/BABY_ARM.md has the sources. */
#define VR_ARM_SCALE        6.25f
#define VR_ARM22_SHOULDER_H 0.6019f   /* shoulder axis above the base plate (m) */
#define VR_ARM22_SHOULDER_B 0.0869f   /* shoulder axis behind the yaw axis (m) */
#define VR_ARM22_L1         0.7500f   /* upper arm */
#define VR_ARM22_L2         0.5632f   /* forearm */
#define VR_ARM22_TOOL       0.2500f   /* wrist-pitch axis to tool tip, on our quick-change flange (tool at 90 deg to the wrist) */
#define VR_ARM22_YAW_LIM    2.356f    /* +- around facing the docks (-y) */
#define VR_ARM22_SHOULDER_LIM 2.356f
#define VR_ARM22_ELBOW_MAX  2.356f    /* 0 .. max */
#define VR_ARM22_WRIST_LIM  1.5708f   /* pitch and roll */
#define VR_ARM22_LIM_MARGIN 0.035f
#define VR_DOCK_Y22        -0.70f     /* docks in the cell frame: bin (-0.375, y), order (+0.375, y); the arm base stands 0.20 m further back */
#define VR_SWING_R          1.00f     /* outside its dock zones the arm stays above VR_SWING_Z beyond this radius */
#define VR_SWING_Z          0.75f
#define VR_TOOL_RACK_X 0.00f   /* v2.1: tool rack in the cell frame (m); the arm goes here to swap cup and fingers */
#define VR_TOOL_RACK_Y -0.45f  /* v2.2: between the docks (was +0.45) */
#define VR_TOOL_RACK_Z 0.50f
#define VR_TOOL_SWAP_S 2.5f

#define VR_MAGIC_ROBOT 0x31525256u       /* 'VRR1' */
#define VR_MAGIC_CELL  0x31435256u       /* 'VRC1' */
#define VR_MAGIC_CMD   0x31425256u       /* 'VRB1' */

/* ---------------- mobile robot <-> brain, every robot cycle (100 Hz) ---------------- */
enum { VR_R_IDLE = 0, VR_R_MOVING, VR_R_LOADING, VR_R_WAITING, VR_R_CHARGING, VR_R_DOWN, VR_R_STOPPED_PERSON };

typedef struct {
    uint32_t magic;          /* VR_MAGIC_ROBOT */
    int32_t  id;
    uint32_t seq;
    float    x, y, heading;  /* pose from the robot's own loop: metres, radians */
    int32_t  state;          /* VR_R_* as the robot sees itself */
    int32_t  tote;           /* tote carried, 0 = none */
    uint64_t t_ns;           /* robot's CLOCK_MONOTONIC */
    uint32_t late_us;        /* how late this cycle woke up */
    uint32_t pad;
} vr_robot_status_t;

typedef struct {
    uint32_t magic;          /* VR_MAGIC_CMD */
    int32_t  action;         /* VR_R_* the robot must be in */
    float    fx, fy, tx, ty; /* current segment, metres */
    uint64_t seg_start_ns;   /* brain clock == CLOCK_MONOTONIC on the same machine */
    uint64_t seg_dur_ns;
    int32_t  tote;           /* tote to carry after a load / 0 after an unload */
    int32_t  quit;           /* 1 = exit cleanly */
} vr_robot_cmd_t;

/* ---------------- picking cell <-> brain ---------------- */
enum { VR_C_IDLE = 0, VR_C_BUSY, VR_C_DONE_OK, VR_C_DONE_FAIL, VR_C_NEED_HELP };
enum { VR_A_NONE = 0, VR_A_PICK, VR_A_HELP_ANSWER, VR_A_TO_MANUAL, VR_A_QUIT };

typedef struct {
    uint32_t magic;          /* VR_MAGIC_CELL */
    int32_t  cell;
    int32_t  state;          /* VR_C_* */
    int32_t  task;           /* task id being worked / just finished, 0 = none */
    int32_t  layer;          /* ladder layer in use or that finished the task: 1..4 */
    int32_t  help_req;       /* id of the open help request when NEED_HELP, else 0 */
    float    gx, gy, gz;     /* last grasp point tried, metres, cell frame */
    uint64_t t_ns;
} vr_cell_status_t;

typedef struct {
    uint32_t magic;          /* VR_MAGIC_CMD */
    int32_t  action;         /* VR_A_* */
    int32_t  task;           /* new task id for PICK; echoes the task for the others */
    int32_t  stock_tote;     /* tote under the camera */
    int32_t  order_tote;     /* tote at the order dock */
    int32_t  slot;           /* 0..5 in the order tote */
    float    help_x, help_y; /* HELP_ANSWER: the point the human clicked, metres, cell frame */
    char     skill[24];      /* v1.9: PICK: name of the skill to ask for this line, e.g. "shaft_v2"; "" = built-in */
} vr_cell_cmd_t;

/* A cell acknowledges DONE_OK / DONE_FAIL until the brain replies with a different task or VR_A_NONE for that task. */
#endif
