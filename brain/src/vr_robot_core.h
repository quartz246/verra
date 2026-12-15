/* SPDX-License-Identifier: MIT
 * vr_robot_core.h - the mobile robot's control step, shared by the robot process (vr_robot.c, one process per
 * robot on QNX) and the fast-shift brain (which steps all robots in-process on a virtual clock). One source for
 * the motion and safety rules, so a fix found in fast shifts is the same fix on the QNX floor.
 */
#ifndef VR_ROBOT_CORE_H
#define VR_ROBOT_CORE_H
#include "vr_ipc.h"

#define VR_LEASE_MS  30     /* 3 cycles without a reply -> hold in place */
#define VR_ROBOT_PERIOD_NS (1000000000ull / VR_ROBOT_HZ)

typedef struct {
    int id;
    float turn_dps, accel, vmax, vel, seg_speed;
    vr_robot_status_t st;
    vr_robot_cmd_t cmd;
    uint64_t last_move, last_reply;
    uint64_t cycles, lease_holds, refused;
} vr_robot_sim_t;

void vr_robot_core_init(vr_robot_sim_t *r, int id, float x, float y, float h, float turn_dps, float accel, float vmax, uint64_t now);
/* one control cycle at time `now` (late = how late this cycle woke up): move along the current command, then fill
 * r->st with the status to report */
void vr_robot_core_step(vr_robot_sim_t *r, uint64_t now, uint64_t late);
/* the brain's reply arrived at `now` */
void vr_robot_core_reply(vr_robot_sim_t *r, const vr_robot_cmd_t *rep, uint64_t now);
#endif
