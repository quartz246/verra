/* SPDX-License-Identifier: MIT
 * vr_robot_core.c - the mobile robot's control step (see vr_robot_core.h). Moved out of vr_robot.c unchanged.
 * Safety rules that live in the robot itself:
 *   - action STOPPED_PERSON / DOWN / WAITING hold the pose the brain sent (no motion)
 *   - command lease: no fresh reply for VR_LEASE_MS -> hold in place, report WAITING
 *   - no teleporting: at most one nominal period of motion per cycle, along the segment
 */
#include "vr_robot_core.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void vr_robot_core_init(vr_robot_sim_t *r, int id, float x, float y, float h, float turn_dps, float accel, float vmax, uint64_t now)
{
    memset(r, 0, sizeof *r);
    r->id = id; r->turn_dps = turn_dps; r->accel = accel; r->vmax = vmax; r->seg_speed = 1.5f;
    r->st.magic = VR_MAGIC_ROBOT; r->st.id = id;
    r->st.x = x; r->st.y = y; r->st.heading = h;
    r->cmd.action = VR_R_WAITING;
    r->cmd.fx = r->cmd.tx = x; r->cmd.fy = r->cmd.ty = y;
    r->last_reply = now;
}

void vr_robot_core_reply(vr_robot_sim_t *r, const vr_robot_cmd_t *rep, uint64_t now)
{
    r->last_reply = now;
    r->cmd = *rep;
}

void vr_robot_core_step(vr_robot_sim_t *r, uint64_t now, uint64_t late)
{
    vr_robot_status_t *st = &r->st;
    const vr_robot_cmd_t *cmd_p = &r->cmd;
    #define cmd (*cmd_p)
    r->cycles++;
    float mdt = r->last_move ? (float)((now - r->last_move) / 1e9) : VR_ROBOT_PERIOD_NS / 1e9f;   /* real time since the last step ... */
    if (mdt > VR_ROBOT_PERIOD_NS / 1e9f) mdt = VR_ROBOT_PERIOD_NS / 1e9f;                            /* ... at most one period: a late cycle never jumps */
    r->last_move = now;

    /*@region robot.follow_segment*/
    /* 1. move. The robot never teleports: each cycle it advances at most one nominal period of motion
     *    (a motor watchdog: a late cycle does not become a long jump), along its segment only (if it is
     *    behind, it first reaches the segment start, so it never cuts a corner), and only while its
     *    command is fresh (command lease). */
    float tx_now, ty_now;
    int lease_ok = now - r->last_reply < VR_LEASE_MS * 1000000ull;
    if (cmd.action == VR_R_MOVING) {
        float s = 1.0f;
        if (cmd.seg_dur_ns > 0) {
            double f = (double)(int64_t)(now - cmd.seg_start_ns) / (double)cmd.seg_dur_ns;
            s = (float)(f < 0 ? 0 : f > 1 ? 1 : f);
        }
        float sdx = cmd.tx - cmd.fx, sdy = cmd.ty - cmd.fy;
        /* still short of this segment's start (we lag): go there first, along the previous segment */
        float ox = st->x - cmd.fx, oy = st->y - cmd.fy;
        float slen = sqrtf(sdx * sdx + sdy * sdy) + 1e-9f;
        float along = (sdx * ox + sdy * oy) / slen, cross = fabsf(sdx * oy - sdy * ox) / slen;   /* metres */
        if ((ox * ox + oy * oy) > 1e-6f && (cross > 0.005f || along < 0)) {
            /* off this segment's line: close the last few cm to its start, but never cut across the floor */
            if (ox * ox + oy * oy > 0.40f * 0.40f) { tx_now = st->x; ty_now = st->y; r->refused++; }
            else { tx_now = cmd.fx; ty_now = cmd.fy; }
        }
        else { tx_now = cmd.fx + sdx * s; ty_now = cmd.fy + sdy * s; }
        if (sdx * sdx + sdy * sdy > 1e-6f) r->seg_speed = sqrtf(sdx * sdx + sdy * sdy) / (cmd.seg_dur_ns / 1e9f + 1e-6f);
    } else {
        tx_now = cmd.fx; ty_now = cmd.fy;                 /* waiting / loading / stopped: the brain's hold point */
    }
    if (cmd.action == VR_R_STOPPED_PERSON || cmd.action == VR_R_DOWN) { tx_now = st->x; ty_now = st->y; }
    if (!lease_ok) {
        /*@region robot.hold*/
        /* no reply from the brain for VR_LEASE_MS: hold exactly where we are and say so (state WAITING) */
        tx_now = st->x; ty_now = st->y;
        r->lease_holds += (cmd.action == VR_R_MOVING);
        /*@end*/
    }
    /*@region robot.turn*/
    /* heading: a differential-drive robot turns in place at its turn rate, and does not move off its line until
     * it faces the way it is going (no lateral slides) */
    int aligned = 1;
    if (cmd.action == VR_R_MOVING && lease_ok) {
        float sdx = cmd.tx - cmd.fx, sdy = cmd.ty - cmd.fy;
        /* not yet at this segment's start (we lag into a corner): finish the way we are going first, turn there */
        float gx = cmd.fx - st->x, gy = cmd.fy - st->y, hx = cosf(st->heading), hy = sinf(st->heading);
        float sl = sqrtf(sdx * sdx + sdy * sdy);
        int corner = sl > 1e-6f && (sdx * hx + sdy * hy) / sl < 0.7071f;      /* new way > 45 degrees off our heading */
        if (corner && gx * gx + gy * gy > 1e-4f && gx * hx + gy * hy > 0) { sdx = gx; sdy = gy; }   /* corner still ahead */
        if (sdx * sdx + sdy * sdy > 1e-8f) {
            float want = atan2f(sdy, sdx), err = want - st->heading;
            while (err > (float)M_PI) err -= 2 * (float)M_PI;
            while (err < -(float)M_PI) err += 2 * (float)M_PI;
            /* the way back is behind us (a dead end: rack slot, pocket, dock): drive out backwards with the heading
             * kept, never turn in place inside the slot (contract v2.1) */
            if (fabsf(err) > 0.75f * (float)M_PI) {
                want += (float)M_PI; err += err > 0 ? -(float)M_PI : (float)M_PI;
                while (want > (float)M_PI) want -= 2 * (float)M_PI;
            }
            float stepw = r->turn_dps * (float)M_PI / 180.0f * mdt;
            if (fabsf(err) <= stepw) st->heading = want; else st->heading += err > 0 ? stepw : -stepw;
            while (st->heading > (float)M_PI) st->heading -= 2 * (float)M_PI;
            while (st->heading < -(float)M_PI) st->heading += 2 * (float)M_PI;
            aligned = fabsf(err) < 5.0f * (float)M_PI / 180.0f;
        }
    }
    /*@end*/
    /*@region robot.drive*/
    /* drive: track the target point - feed-forward the plan's own speed plus a correction on the gap - within
     * the robot's limits: speed <= vmax, acceleration and braking <= accel; brake onto a target that stands still.
     * The robot only moves once it faces its path (robot.turn), so it never slides sideways. Safety stops
     * (person, down) are immediate. */
    {
        float dt = mdt > 1e-4f ? mdt : 1e-4f;
        float dx = tx_now - st->x, dy = ty_now - st->y, d = sqrtf(dx * dx + dy * dy);
        float vff = 0;
        if (cmd.action == VR_R_MOVING && lease_ok && cmd.seg_dur_ns > 0 &&
            (int64_t)(now - cmd.seg_start_ns) < (int64_t)(cmd.seg_dur_ns + 2 * VR_ROBOT_PERIOD_NS))   /* the segment's own speed */
            vff = (float)(sqrt((cmd.tx - cmd.fx) * (cmd.tx - cmd.fx) + (cmd.ty - cmd.fy) * (cmd.ty - cmd.fy)) / (cmd.seg_dur_ns / 1e9));
        float want = aligned ? vff + 6.0f * d : 0.0f;
        if (want > d / dt + vff) want = d / dt + vff;
        if (want > r->vmax) want = r->vmax;
        if (vff == 0 && want > sqrtf(2.0f * r->accel * d)) want = sqrtf(2.0f * r->accel * d);   /* target standing still: brake to it */
        if (want > r->vel + r->accel * dt) want = r->vel + r->accel * dt;
        if (want < r->vel - r->accel * dt) want = r->vel - r->accel * dt;
        if (want < 0) want = 0;
        if (cmd.action == VR_R_STOPPED_PERSON || cmd.action == VR_R_DOWN) want = 0;   /* safety brake: immediate */
        r->vel = want;
        float stepd = r->vel * dt;
        if (d > 1e-5f && stepd > 0) { float k = stepd >= d ? 1.0f : stepd / d; st->x += dx * k; st->y += dy * k; }
        if (d <= 1e-5f && vff == 0) r->vel = 0;
    }
    /*@end*/
    /*@end*/
    /* 2. the status to report */
    st->seq++;
    st->state = lease_ok ? cmd.action : VR_R_WAITING;
    st->tote = cmd.tote;
    st->t_ns = now;
    st->late_us = (uint32_t)(late / 1000);
    #undef cmd
}
