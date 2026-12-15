/* SPDX-License-Identifier: MIT
 * shaft_slowsearch - PLANTED FAULT for the ops-loop demo (qnx3, Dec 13). Written on purpose; the film says so.
 * The bug is a real one an engineer could write: to find "the shaft on top that is most free of its neighbours"
 * it compares every high pixel with every other high pixel - O(n^2) in the number of item pixels. On a sparse tote
 * (1-2 shafts) that is ~1-2 thousand pixels and a few ms; on a crowded tote (4-6 shafts) it is ~2-3x10^7 distance checks and the
 * answer overruns the cell's 50 ms budget, so the fence strikes it and, after three strikes, rolls it back.
 * Otherwise it is a sensible shaft skill: fingers across the shaft at the chosen spot.
 */
#include "verra_skill.h"
#include <math.h>

#define STEP 1                    /* every pixel */
#define MAXP (256 * 256)

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    static short px[MAXP], py[MAXP]; static float pz[MAXP];   /* scratch, rewritten on every call */
    int np = 0;
    for (int j = 0; j < f->h; j += STEP)
        for (int i = 0; i < f->w; i += STEP) {
            float z = f->z[j * f->w + i];
            if (z > f->zfloor + 0.020f && np < MAXP) { px[np] = (short)i; py[np] = (short)j; pz[np] = z; np++; }
        }
    if (np == 0) { out->n = 0; return 0; }
    /* THE BUG: for every high pixel, scan all others to find its nearest pixel that is clearly lower (a gap or a
     * neighbour's edge). The pixel with the largest such distance is "the most free" top point. O(np^2). */
    int best = 0; float bestd = -1.f;
    for (int a = 0; a < np; a++) {
        float dmin = 1e9f;
        for (int b = 0; b < np; b++) {
            float dx = (float)(px[a] - px[b]), dy = (float)(py[a] - py[b]);
            float d = (float)hypot(dx, dy);                    /* true distance, in pixels (computed for every pair) */
            if (pz[b] > pz[a] - 0.015f) continue;            /* only clearly lower pixels count as "not this shaft" */
            if (d < dmin) dmin = d;
        }
        if (dmin > bestd || (dmin == bestd && pz[a] > pz[best])) { bestd = dmin; best = a; }
    }
    float tx = f->x0 + (px[best] + 0.5f) * f->res, ty = f->y0 + (py[best] + 0.5f) * f->res;
    /* use the built-in finger pair nearest to that point (it already has a safe opening and closing direction) */
    int bi = -1; float bd = 1e9f;
    for (int k = 0; k < n; k++) {
        if (c[k].tool != VS_FINGERS) continue;
        float d = hypotf(c[k].x - tx, c[k].y - ty);
        if (d < bd) { bd = d; bi = k; }
    }
    out->n = 0;
    if (bi < 0) return 0;
    vr_attempt_t *a = &out->a[out->n++];
    a->tool = VS_FINGERS; a->nudge_first = 0; a->dwell_ms = 400;
    a->x = c[bi].x; a->y = c[bi].y; a->z = c[bi].z; a->yaw = c[bi].yaw; a->open = c[bi].open;
    a->approach_speed = 0.3f; a->press_mm = 0;
    const char *m = "fingers on the most isolated shaft";
    for (int i = 0; m[i] && i < 63; i++) { out->note[i] = m[i]; out->note[i + 1] = 0; }
    return out->n;
}
