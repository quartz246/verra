/* shaft_v1 - gear shafts (44 mm steel cylinder, 250 mm, 0.95 kg).
 * An 18 mm cup never seals on a 22 mm-radius cylinder (sag ~8 mm across the cup), so never use suction.
 * Fingers only: find the shaft axis (yaw of the narrowest width through the seed), slide to the middle of the
 * shaft along the axis (heavy: twists out if gripped off-centre), close across it, check both fingers fit.
 */
#include "../common/verra_skill.h"
#include <math.h>

#define PI_F 3.14159265f
#define NYAW 24

typedef struct { float x, y, z, yaw, open, s; } g_t;

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

/* build a grasp from a seed point; returns 1 if usable */
static int make_grasp(const vr_frame_t *f, float sx, float sy, g_t *g)
{
    float best = 1e9f, byaw = 0, bcx = sx, bcy = sy;
    for (int k = 0; k < NYAW; k++) {
        float yaw = k * PI_F / NYAW, cx, cy;
        float w = vs_width(f, sx, sy, yaw, 0.012f, &cx, &cy);
        if (w > 0 && w < best) { best = w; byaw = yaw; bcx = cx; bcy = cy; }
    }
    if (best < 0.030f || best > 0.060f) return 0;                    /* not one shaft across */
    /* along the axis: find the shaft's ends, grip at its middle */
    float ax = byaw + 0.5f * PI_F, mx, my, s = 0;
    float len = vs_width(f, bcx, bcy, ax, 0.012f, &mx, &my);
    if (len > 0.20f && len < 0.30f) { bcx = mx; bcy = my; s += 0.5f; }
    else if (len > 0.30f) s -= 0.3f;                                   /* crossing/touching: unsure middle */
    else return 0;                                                     /* too short: likely mostly covered */
    /* re-centre across at the middle */
    float cx, cy, w2 = vs_width(f, bcx, bcy, byaw, 0.012f, &cx, &cy);
    if (w2 < 0.030f || w2 > 0.060f) return 0;
    bcx = cx; bcy = cy;
    float top = vs_z(f, bcx, bcy);
    if (top < f->zfloor + 0.030f) return 0;
    float open = 0.074f, d = 0.5f * open + 0.5f * VS_F_T;
    float ux = cosf(byaw), uy = sinf(byaw);
    float x1 = bcx + ux * d, y1 = bcy + uy * d, x2 = bcx - ux * d, y2 = bcy - uy * d;
    if (x1 < f->tx0 || x1 > f->tx1 || y1 < f->ty0 || y1 > f->ty1) return 0;
    if (x2 < f->tx0 || x2 > f->tx1 || y2 < f->ty0 || y2 > f->ty1) return 0;
    float ff = fmaxf(vs_finger_floor(f, x1, y1, byaw), vs_finger_floor(f, x2, y2, byaw));
    float z = top - 0.026f;                                            /* a bit below the axis: cradle it */
    if (ff > z - 0.003f) { z = ff + 0.003f; if (z > top - 0.016f) return 0; s -= 0.3f; }
    z = clampf(z, f->zfloor + 0.004f, f->zfloor + 0.29f);
    g->x = clampf(bcx, f->tx0 + 0.002f, f->tx1 - 0.002f);
    g->y = clampf(bcy, f->ty0 + 0.002f, f->ty1 - 0.002f);
    g->z = z; g->yaw = byaw; g->open = open;
    g->s = s + 4.f * (top - f->zfloor) + (fabsf(best - 0.044f) < 0.008f ? 0.3f : 0.f);
    return 1;
}

static void put(const vr_frame_t *f, vr_plan_t *out, float x, float y, float z, float yaw, float open, int nudge)
{
    vr_attempt_t *a = &out->a[out->n++];
    a->tool = VS_FINGERS; a->nudge_first = (uint8_t)nudge; a->dwell_ms = 500;
    a->x = clampf(x, f->tx0 + 0.002f, f->tx1 - 0.002f);
    a->y = clampf(y, f->ty0 + 0.002f, f->ty1 - 0.002f);
    a->z = clampf(z, f->zfloor + 0.002f, f->zfloor + 0.29f);
    a->yaw = yaw; a->open = clampf(open, 0.05f, VS_F_MAXOPEN);
    a->approach_speed = 0.2f; a->press_mm = 0;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    g_t g[VS_MAX_CANDS + 1];
    int ng = 0;
    out->n = 0; out->note[0] = 0;
    if (n > VS_MAX_CANDS) n = VS_MAX_CANDS;
    if (n < 0) n = 0;
    float hx, hy, hz; vs_highest(f, &hx, &hy, &hz);
    for (int i = -1; i < n && ng < VS_MAX_CANDS + 1; i++) {
        float sx = i < 0 ? hx : c[i].x, sy = i < 0 ? hy : c[i].y;
        int dup = 0;
        for (int q = 0; q < ng; q++) if (hypotf(g[q].x - sx, g[q].y - sy) < 0.015f) dup = 1;
        if (dup) continue;
        if (make_grasp(f, sx, sy, &g[ng])) ng++;
    }
    /* pick up to 4, best first, on different shafts */
    int used[VS_MAX_CANDS + 1] = {0};
    for (int k = 0; k < 4; k++) {
        int b = -1; float bs = -1e9f;
        for (int i = 0; i < ng; i++) {
            if (used[i]) continue;
            float s = g[i].s;
            for (int q = 0; q < out->n; q++)
                if (hypotf(out->a[q].x - g[i].x, out->a[q].y - g[i].y) < 0.05f) s -= 2.f;
            if (s > bs) { bs = s; b = i; }
        }
        if (b < 0) break;
        used[b] = 1;
        put(f, out, g[b].x, g[b].y, g[b].z, g[b].yaw, g[b].open, 0);
    }
    /* top up with the built-in finger candidates (never suction) */
    for (int k = out->n; k < 5; k++) {
        int b = -1; float bs = -1e9f;
        for (int i = 0; i < n; i++) {
            if (c[i].tool != VS_FINGERS) continue;
            float s = c[i].score + 2.f * (c[i].z - f->zfloor);
            int near = 0;
            for (int q = 0; q < out->n; q++)
                if (hypotf(out->a[q].x - c[i].x, out->a[q].y - c[i].y) < 0.03f) near = 1;
            if (near) continue;
            if (s > bs) { bs = s; b = i; }
        }
        if (b < 0) break;
        put(f, out, c[b].x, c[b].y, c[b].z, c[b].yaw, c[b].open, 0);
    }
    if (out->n == 0 && f->pass == 0) put(f, out, hx, hy, hz - 0.03f, 0, 0.074f, 1);
    if (out->n == 0) return 0;
    const char *m = "fingers across shaft, middle";
    for (int i = 0; m[i] && i < 63; i++) { out->note[i] = m[i]; out->note[i + 1] = 0; }
    return out->n;
}
