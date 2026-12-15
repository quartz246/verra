/* SYNTHETIC DEMO FILE written by hub/tools/gen_telemetry.py to build the page.
 * It is NOT output of the engineer agent and it never ran on a cell. */
#include "verra_skill.h"

/* cable_v1: pick a cable with the two-finger gripper across its narrowest width. */
int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    int k = 0;
    for (int i = 0; i < n && k < 6; i++) {
        if (c[i].tool != VR_TOOL_FINGERS) continue;
        float w = vr_width_across(f, c[i].x, c[i].y, c[i].yaw);
        if (w < 0.012f || w > 0.070f) continue;          /* fingers open 12..70 mm */
        out->a[k].tool = VR_TOOL_FINGERS;
        out->a[k].x = c[i].x; out->a[k].y = c[i].y; out->a[k].z = c[i].z - 0.01f;
        out->a[k].yaw = c[i].yaw;
        out->a[k].approach_speed = 0.15f;
        out->a[k].press_mm = 6; out->a[k].dwell_ms = 120; out->a[k].nudge_first = (k == 0);
        k++;
    }
    out->n = k;
    return k;
}
