/* gear_shaft_v1 - steel shaft, 44 mm dia x 250 mm, 0.95 kg, lying on its side.
 * A 36 mm cup never seals on a 44 mm cylinder (9 mm sag across the cup), so fingers only.
 * For each seed point: find the shaft axis (narrowest width direction), walk along the axis to find both
 * ends and grip at the MIDDLE of the length (centre of mass), closing across the shaft, tips just below the
 * equator, only where both fingers have free room. Top of the pile first, distinct shafts, up to 4 tries. */
#include "verra_skill.h"
#include <math.h>
#include <string.h>

#define PI_F 3.14159265f
#define MAXS 24

typedef struct { float x, y, z, yaw, open, s; } shot_t;

static int inside(const vr_frame_t *f, float x, float y, float m)
{
    return x > f->tx0 + m && x < f->tx1 - m && y > f->ty0 + m && y < f->ty1 - m;
}

/* try to make a centred grasp on the shaft through (x,y); returns 1 and fills *g on success */
static int shaft_grasp(const vr_frame_t *f, float x, float y, shot_t *g)
{
    if (vs_z(f, x, y) < f->zfloor + 0.030f) return 0;              /* tote floor, not a shaft */
    float bw = 1e9f, byaw = 0, cx, cy;
    for (int k = 0; k < 12; k++) {                                 /* across = narrowest direction */
        float yaw = k * PI_F / 12.f;
        float w = vs_width(f, x, y, yaw, 0.015f, &cx, &cy);
        if (w > 0 && w < bw) { bw = w; byaw = yaw; }
    }
    if (bw < 0.030f || bw > 0.060f) return 0;
    float ax = byaw + PI_F / 2.f;                                  /* along the shaft */
    float L = vs_width(f, x, y, ax, 0.030f, &cx, &cy);
    if (L < 0.15f || L > 0.32f) return 0;                          /* ends hidden or not one shaft */
    float mx, my;                                                  /* recentre across at the middle */
    float w = vs_width(f, cx, cy, byaw, 0.015f, &mx, &my);
    if (w < 0.030f || w > 0.060f) return 0;
    float L2 = vs_width(f, mx, my, ax, 0.030f, &cx, &cy);          /* refine the middle once more */
    if (L2 > 0.15f && L2 < 0.32f && hypotf(cx - mx, cy - my) < 0.03f) {
        float w2 = vs_width(f, cx, cy, byaw, 0.015f, &mx, &my);
        if (w2 < 0.030f || w2 > 0.060f) return 0;
    }
    if (!inside(f, mx, my, 0.01f)) return 0;
    float top = vs_z(f, mx, my);
    float open = w + 0.030f; if (open > VS_F_MAXOPEN) open = VS_F_MAXOPEN;
    float off = open * 0.5f + VS_F_T * 0.5f, ux = cosf(byaw), uy = sinf(byaw);
    static const float dz[4] = { 0.032f, 0.028f, 0.025f, 0.022f };
    for (int k = 0; k < 4; k++) {                                  /* lowest tip height with free room */
        float z = top - dz[k];
        if (z < f->zfloor + 0.002f) z = f->zfloor + 0.002f;
        float f1 = vs_finger_floor(f, mx + ux * off, my + uy * off, byaw);
        float f2 = vs_finger_floor(f, mx - ux * off, my - uy * off, byaw);
        if (f1 <= z - 0.003f && f2 <= z - 0.003f) {
            g->x = mx; g->y = my; g->z = z; g->open = open;
            g->yaw = byaw > PI_F / 2.f ? byaw - PI_F : byaw;
            g->s = 3.f * (top - f->zfloor) - 0.5f * (float)k - 0.5f * fabsf(L - 0.25f)
                   - 2.f * fabsf(w - 0.044f);
            return 1;
        }
    }
    return 0;
}

static void put(vr_plan_t *out, float x, float y, float z, float yaw, float open, int nudge)
{
    vr_attempt_t *a = &out->a[out->n++];
    memset(a, 0, sizeof *a);
    a->tool = VS_FINGERS; a->nudge_first = (uint8_t)nudge; a->dwell_ms = 500;
    a->x = x; a->y = y; a->z = z; a->yaw = yaw; a->open = open;
    a->approach_speed = 0.25f; a->press_mm = 0;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    shot_t s[MAXS]; int ns = 0;
    float hx, hy, hz; vs_highest(f, &hx, &hy, &hz);
    if (n > VS_MAX_CANDS) n = VS_MAX_CANDS;
    out->n = 0;
    for (int i = -1; i < n && ns < MAXS; i++) {
        float x = i < 0 ? hx : c[i].x, y = i < 0 ? hy : c[i].y;
        shot_t g;
        if (!inside(f, x, y, 0.0f) || !shaft_grasp(f, x, y, &g)) continue;
        int dup = 0;
        for (int q = 0; q < ns; q++)
            if (hypotf(s[q].x - g.x, s[q].y - g.y) < 0.04f) { dup = 1; if (g.s > s[q].s) s[q] = g; break; }
        if (!dup) s[ns++] = g;
    }
    for (int k = 0; k < 4 && ns > 0; k++) {                        /* best first */
        int b = 0;
        for (int q = 1; q < ns; q++) if (s[q].s > s[b].s) b = q;
        put(out, s[b].x, s[b].y, s[b].z, s[b].yaw, s[b].open, 0);
        s[b] = s[--ns];
    }
    if (out->n == 0) {                                             /* no clean shaft in view */
        int nud = f->pass == 0;
        for (int i = 0; i < n && out->n < 3; i++) {
            if (c[i].tool != VS_FINGERS || !inside(f, c[i].x, c[i].y, 0.005f)) continue;
            float z = c[i].z, o = c[i].open;
            if (z < f->zfloor) z = f->zfloor; if (z > f->zfloor + 0.29f) z = f->zfloor + 0.29f;
            if (o > VS_F_MAXOPEN) o = VS_F_MAXOPEN; if (o < 0.02f) o = 0.02f;
            put(out, c[i].x, c[i].y, z, c[i].yaw, o, nud && out->n == 0);
        }
        if (out->n == 0 && inside(f, hx, hy, 0.005f)) {
            float z = hz - 0.03f; if (z < f->zfloor) z = f->zfloor;
            if (z > f->zfloor + 0.29f) z = f->zfloor + 0.29f;
            put(out, hx, hy, z, 0, 0.075f, nud);
        }
    }
    const char *m = out->n && !out->a[0].nudge_first ? "fingers across shaft, mid-length" : "fallback";
    strncpy(out->note, m, 63); out->note[63] = 0;
    return out->n;
}
