/* SPDX-License-Identifier: MIT
 * hose_coil_v1 - hand-written example skill (qnx3), proves the skill path without the agent.
 * Hose coils: an 18 mm suction cup never seals on a 26 mm tube, so use the fingers. Close ACROSS one tube
 * section (the narrow width, ~26 mm), which puts the coil's centre of mass on the closing line: no twist.
 * Take the built-in finger pairs, keep the narrow ones, highest coil first; up to 3 attempts; if none, nudge first.
 */
#include "../../common/verra_skill.h"
#include <math.h>

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    int used[VS_MAX_CANDS] = {0};
    out->n = 0;
    for (int k = 0; k < 3; k++) {
        int best = -1; float bs = -1e9f;
        for (int i = 0; i < n; i++) {
            if (used[i] || c[i].tool != VS_FINGERS) continue;
            if (c[i].open < 0.030f || c[i].open > 0.070f) continue;          /* one tube, not two */
            float s = c[i].score + 2.f * (c[i].z - f->zfloor);              /* top of the pile first */
            for (int q = 0; q < out->n; q++)                                 /* spread the tries */
                if (hypotf(out->a[q].x - c[i].x, out->a[q].y - c[i].y) < 0.03f) s -= 1.f;
            if (s > bs) { bs = s; best = i; }
        }
        if (best < 0) break;
        used[best] = 1;
        vr_attempt_t *a = &out->a[out->n++];
        a->tool = VS_FINGERS; a->nudge_first = 0; a->dwell_ms = 400;
        a->x = c[best].x; a->y = c[best].y; a->z = c[best].z; a->yaw = c[best].yaw; a->open = c[best].open;
        a->approach_speed = 0.3f; a->press_mm = 0;
    }
    if (out->n == 0 && f->pass == 0) {            /* nothing graspable in view: stir first, then plan again */
        vr_attempt_t *a = &out->a[out->n++];
        float x, y, z; vs_highest(f, &x, &y, &z);
        a->tool = VS_FINGERS; a->nudge_first = 1; a->dwell_ms = 400; a->x = x; a->y = y; a->z = z;
        a->yaw = 0; a->open = 0.05f; a->approach_speed = 0.3f; a->press_mm = 0;
    }
    const char *m = "fingers across one tube";
    for (int i = 0; m[i] && i < 63; i++) { out->note[i] = m[i]; out->note[i + 1] = 0; }
    return out->n;
}
