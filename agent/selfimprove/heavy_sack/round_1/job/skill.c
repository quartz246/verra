/* heavy_sack_v1 - grit sacks, 220 x 150 x <=70 mm, 1.6 kg, soft porous weave, lying flat and overlapping.
 * Fingers cannot span a 150 mm sack (max open 110 mm): field shows 0/25 finger holds. Use suction only, and
 * put the cup at the centre of mass of the TOP, fully exposed sack (heavy: an off-centre cup peels off),
 * on the smoothest spot near that centre. Porous cloth: slow approach, deep press, long vacuum dwell.
 */
#include "verra_skill.h"
#include <math.h>
#include <string.h>

#define MAXP 24
typedef struct { float cx, cy, z, area, edge, tilt, sc; } pat_t;

static float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    pat_t P[MAXP]; int np = 0;
    float mx = 0.025f;
    float X0 = f->tx0 + mx, X1 = f->tx1 - mx, Y0 = f->ty0 + mx, Y1 = f->ty1 - mx;
    float hx, hy, hz; vs_highest(f, &hx, &hy, &hz);
    memset(out, 0, sizeof(*out));
    /* seeds: a coarse grid over the tote plus the built-in candidates */
    int gx = 16, gy = 11, ns = gx * gy + (n < VS_MAX_CANDS ? n : VS_MAX_CANDS);
    for (int s = 0; s < ns && np < MAXP; s++) {
        float x, y;
        if (s < gx * gy) { x = X0 + (X1 - X0) * ((s % gx) + 0.5f) / gx; y = Y0 + (Y1 - Y0) * ((s / gx) + 0.5f) / gy; }
        else { x = c[s - gx * gy].x; y = c[s - gx * gy].y; }
        if (vs_z(f, x, y) < f->zfloor + 0.012f) continue;
        vs_patch_t p;
        if (!vs_patch(f, x, y, &p)) continue;
        if (p.area_m2 < 0.008f) continue;                 /* scrap of a buried sack */
        int dup = 0;
        for (int q = 0; q < np; q++)
            if (hypotf(P[q].cx - p.cx, P[q].cy - p.cy) < 0.02f && fabsf(P[q].z - p.zmean) < 0.01f) { dup = 1; break; }
        if (dup) continue;
        pat_t *t = &P[np++];
        t->cx = p.cx; t->cy = p.cy; t->z = p.zmean; t->area = p.area_m2; t->edge = p.edge_m; t->tilt = p.tilt_deg;
        /* full sack visible ~0.033 m2; bigger = merged with a neighbour (centroid not the CoM) */
        float full = 0.033f, fa = t->area / full;
        float sc = 0.f;
        sc += 10.f * (t->z - f->zfloor);                  /* top of the pile first (10 per 10 cm ~ 1) */
        sc += fa < 1.f ? 1.5f * fa : 1.5f - 1.2f * (fa - 1.f);
        sc += 8.f * (t->edge > 0.06f ? 0.06f : t->edge);
        sc -= 0.02f * t->tilt;
        t->sc = sc;
    }
    /* order patches by score */
    for (int i = 0; i < np; i++) for (int j = i + 1; j < np; j++)
        if (P[j].sc > P[i].sc) { pat_t tmp = P[i]; P[i] = P[j]; P[j] = tmp; }

    for (int i = 0; i < np && out->n < 4; i++) {
        /* best cup spot near the centroid: smooth, flat, inside the face */
        float bx = 0, by = 0, bs = -1e9f;
        for (int dj = -5; dj <= 5; dj++) for (int di = -5; di <= 5; di++) {
            float x = P[i].cx + di * 0.006f, y = P[i].cy + dj * 0.006f;
            if (x < X0 || x > X1 || y < Y0 || y > Y1) continue;
            float ed = vs_edge_dist(f, x, y);
            if (ed < VS_CUP_R + 0.008f) continue;
            float zz = vs_cup_z(f, x, y);
            if (fabsf(zz - P[i].z) > 0.015f) continue;     /* still on this sack */
            float r = vs_rough_mm(f, x, y), sl = vs_slope_deg(f, x, y);
            if (sl > 25.f || r > 6.f) continue;
            float s = -0.35f * r - 0.04f * sl - 30.f * hypotf(x - P[i].cx, y - P[i].cy);
            if (s > bs) { bs = s; bx = x; by = y; }
        }
        if (bs < -1e8f) continue;
        vr_attempt_t *a = &out->a[out->n++];
        a->tool = VS_SUCTION; a->nudge_first = 0; a->dwell_ms = 1000;
        a->x = bx; a->y = by;
        a->z = clampf(vs_cup_z(f, bx, by), f->zfloor + 0.002f, f->zfloor + 0.29f);
        a->yaw = 0; a->open = 0; a->approach_speed = 0.12f; a->press_mm = 12.f;
    }
    if (out->n == 0) {
        if (f->pass != 0) return 0;                       /* let the built-in try */
        vr_attempt_t *a = &out->a[out->n++];
        float x = clampf(hx, X0, X1), y = clampf(hy, Y0, Y1);
        a->tool = VS_SUCTION; a->nudge_first = 1; a->dwell_ms = 1000; a->x = x; a->y = y;
        a->z = clampf(vs_cup_z(f, x, y), f->zfloor + 0.002f, f->zfloor + 0.29f);
        a->approach_speed = 0.12f; a->press_mm = 12.f;
    }
    strncpy(out->note, "suction at CoM of top sack", 63);
    return out->n;
}
