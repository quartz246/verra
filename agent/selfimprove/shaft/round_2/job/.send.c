/* shaft_v7 (from v6: rank free, level, full-length shafts first; roomier finger clearance; slow approach)
 * gear shafts (44 mm x 250 mm steel cylinders, 0.95 kg) lying loose.
 * A 18 mm cup never seals on a 44 mm cylinder (field: 0/63 suction holds), so fingers only.
 * Find each shaft's axis from the height map (direction of minimum width), walk along the axis to find
 * both ends (ignoring shafts crossing on top), grip ACROSS the shaft at its axial middle (centre of mass,
 * no twist), tips just below the equator, with clearance checked for both fingers. Top shafts first. */
#include "../../../common/verra_skill.h"
#include <math.h>

#define PI_F 3.14159265f
typedef struct { float x, y, z, yaw, open, s, mx, my, ax, ay, L; } sh_t;

static float wid(const vr_frame_t *f, float x, float y, float a, float *cx, float *cy)
{
    float w = vs_width(f, x, y, a, 0.015f, cx, cy);
    return w < 0 ? 1.f : w;
}
/* walk along unit (ux,uy) from (x,y) at height z0; returns distance to the end of this shaft */
static float walk(const vr_frame_t *f, float x, float y, float z0, float ux, float uy, int *occ, float *zend)
{
    float own = z0, s = 0.f;
    for (s = 0.003f; s < 0.30f; s += 0.003f) {
        float z = vs_z(f, x + ux * s, y + uy * s);
        if (z > own + 0.008f) { (*occ)++; continue; }      /* something lying on top: skip it */
        if (z < own - 0.010f || z < f->zfloor + 0.012f) break;
        own = z;
    }
    *zend = own;
    return s - 0.003f;
}
static int inside(const vr_frame_t *f, float x, float y, float m)
{
    return x > f->tx0 + m && x < f->tx1 - m && y > f->ty0 + m && y < f->ty1 - m;
}
/* try to find a grasp on the shaft under seed (x,y); 1 if found */
static int analyse(const vr_frame_t *f, float x, float y, sh_t *o)
{
    float cx = x, cy = y, best = 0, bw = 9, a, w, tx, ty;
    for (int it = 0; it < 2; it++) {                       /* across direction = minimum width */
        bw = 9;
        for (int k = 0; k < 18; k++) {
            a = k * PI_F / 18; w = wid(f, cx, cy, a, &tx, &ty);
            if (w < bw) { bw = w; best = a; }
        }
        for (int k = -4; k <= 4; k++) {
            a = best + k * 0.0436f; w = wid(f, cx, cy, a, &tx, &ty);
            if (w < bw) { bw = w; best = a; }
        }
        wid(f, cx, cy, best, &tx, &ty); cx = tx; cy = ty;
    }
    if (bw < 0.030f || bw > 0.058f) return 0;              /* not one shaft seen across */
    float ux = cosf(best), uy = sinf(best), ax = -uy, ay = ux, z0 = vs_z(f, cx, cy);
    if (z0 < f->zfloor + 0.030f) return 0;
    int occ = 0;
    float ep, en;
    float sp = walk(f, cx, cy, z0, ax, ay, &occ, &ep), sn = walk(f, cx, cy, z0, -ax, -ay, &occ, &en);
    float L = sp + sn, mid = (sp - sn) * 0.5f;
    float mx = cx + ax * mid, my = cy + ay * mid;
    o->mx = mx; o->my = my; o->ax = ax; o->ay = ay; o->L = L;
    if (L < 0.10f) return 0;
    /* grasp near the middle along the axis; slide a little if the fingers do not fit */
    const float sh[7] = {0, 0.015f, -0.015f, 0.03f, -0.03f, 0.045f, -0.045f};
    for (int i = 0; i < 7; i++) {
        float gx = mx + ax * sh[i], gy = my + ay * sh[i], qx, qy;
        if (wid(f, gx, gy, best, &qx, &qy) > 0.058f) continue;
        gx = qx; gy = qy;
        if (!inside(f, gx, gy, 0.01f)) continue;
        float zt = vs_z(f, gx, gy);
        if (zt > z0 + 0.008f + fabsf(mid + sh[i]) * 0.2f) continue;  /* on the crossing shaft, not ours */
        for (int d = 0; d < 4; d++) {                      /* roomy clearance first, then tight */
            float z = zt - ((d & 1) ? 0.025f : 0.030f), op = 0.072f, mg = d < 2 ? 0.007f : 0.003f;
            if (z < f->zfloor + 0.004f) z = f->zfloor + 0.004f;
            float r = op * 0.5f + VS_F_T * 0.5f, ro = r + (d < 2 ? 0.006f : 0.f);
            float p1x = gx + ux * r, p1y = gy + uy * r, p2x = gx - ux * r, p2y = gy - uy * r;
            if (!inside(f, gx + ux * ro, gy + uy * ro, 0.002f) || !inside(f, gx - ux * ro, gy - uy * ro, 0.002f)) continue;
            float f1 = vs_finger_floor(f, p1x, p1y, best), f2 = vs_finger_floor(f, p2x, p2y, best);
            if (f1 > z - mg || f2 > z - mg) continue;
            float cl = z - (f1 > f2 ? f1 : f2); if (cl > 0.02f) cl = 0.02f;
            if (d < 2 && (vs_finger_floor(f, gx + ux * ro, gy + uy * ro, best) > z - mg ||
                          vs_finger_floor(f, gx - ux * ro, gy - uy * ro, best) > z - mg)) continue;
            o->x = gx; o->y = gy; o->z = z; o->yaw = best; o->open = op;
            float tilt = fabsf(ep - en);                   /* one end propped up on another shaft */
            o->s = 3.f * (zt - f->zfloor) - 2.f * fabsf(sh[i]) - 0.04f * (d & 1) - 0.15f * (d >> 1)
                 - (occ ? 0.5f + 0.01f * occ : 0) - (L < 0.225f || L > 0.275f ? 0.4f : 0)
                 - (tilt > 0.012f ? 6.f * tilt : 0) + 0.f * cl;
            return 1;
        }
    }
    return 0;
}
static float segd(const sh_t *s, float x, float y)
{
    float t = (x - s->mx) * s->ax + (y - s->my) * s->ay, h = s->L * 0.5f;
    t = t > h ? h : (t < -h ? -h : t);
    return hypotf(x - s->mx - s->ax * t, y - s->my - s->ay * t);
}
static void put(vr_plan_t *out, float x, float y, float z, float yaw, float op, int nudge)
{
    vr_attempt_t *a = &out->a[out->n++];
    a->tool = VS_FINGERS; a->nudge_first = nudge; a->dwell_ms = 600;   /* heavy: firm close */
    a->x = x; a->y = y; a->z = z; a->yaw = yaw; a->open = op;
    a->approach_speed = 0.12f; a->press_mm = 0;                         /* slow: do not roll it */
}
int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    sh_t S[24]; int ns = 0, nseen = 0; sh_t seen[48];
    float sx[160], sy[160]; int nseed = 0;
    float hx, hy, hz; vs_highest(f, &hx, &hy, &hz);
    sx[nseed] = hx; sy[nseed++] = hy;
    for (int i = 0; i < n && nseed < 80; i++) { sx[nseed] = c[i].x; sy[nseed++] = c[i].y; }
    for (int j = 5; j < f->h && nseed < 160; j += 10)
        for (int i = 5; i < f->w && nseed < 160; i += 10)
            if (f->z[j * f->w + i] > f->zfloor + 0.030f) {
                sx[nseed] = f->x0 + (i + 0.5f) * f->res; sy[nseed++] = f->y0 + (j + 0.5f) * f->res;
            }
    out->n = 0;
    for (int k = 0; k < nseed; k++) {
        if (!inside(f, sx[k], sy[k], 0.005f) || vs_z(f, sx[k], sy[k]) < f->zfloor + 0.030f) continue;
        int skip = 0;
        for (int q = 0; q < nseen && !skip; q++) if (segd(&seen[q], sx[k], sy[k]) < 0.018f) skip = 1;
        if (skip) continue;
        sh_t t; t.L = 0;
        int ok = analyse(f, sx[k], sy[k], &t);
        if (t.L >= 0.10f && nseen < 48) seen[nseen++] = t;
        if (!ok) continue;
        int dup = -1;
        for (int q = 0; q < ns; q++) if (hypotf(S[q].x - t.x, S[q].y - t.y) < 0.04f) dup = q;
        if (dup >= 0) { if (t.s > S[dup].s) S[dup] = t; }
        else if (ns < 24) S[ns++] = t;
    }
    for (int k = 0; k < ns && out->n < 4; k++) {            /* best first */
        int b = k;
        for (int q = k + 1; q < ns; q++) if (S[q].s > S[b].s) b = q;
        sh_t t = S[k]; S[k] = S[b]; S[b] = t;
        int near = 0;                                        /* a miss disturbs that spot: go elsewhere */
        for (int q = 0; q < out->n; q++) if (hypotf(out->a[q].x - S[k].x, out->a[q].y - S[k].y) < 0.10f) near = 1;
        if (near) continue;
        float yw = S[k].yaw; if (yw >= PI_F) yw -= PI_F;
        put(out, S[k].x, S[k].y, S[k].z, yw, S[k].open, 0);
    }
    if (out->n == 0) {
        if (f->pass == 0) put(out, hx, hy, hz - 0.03f, 0, 0.072f, 1);
        else
            for (int i = 0; i < n && out->n < 3; i++)
                if (c[i].tool == VS_FINGERS) put(out, c[i].x, c[i].y, c[i].z, c[i].yaw, c[i].open, 0);
    }
    const char *m = "fingers across shaft at its middle";
    for (int i = 0; m[i] && i < 63; i++) { out->note[i] = m[i]; out->note[i + 1] = 0; }
    return out->n;
}
