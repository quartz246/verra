/* shaft_v1 - gear shafts (steel cylinder d44 x 250 mm, 0.95 kg), loose, sometimes crossing.
 * A 36 mm cup never seals on a 44 mm cylinder (9 mm sag), so fingers: find each shaft in the height map,
 * fit its axis, close ACROSS it (44 mm) at the middle of its length (centre of mass), fingers below the
 * equator, both finger slots checked free. Topmost, uncovered shafts first; spread over distinct shafts.
 */
#include "../common/verra_skill.h"
#include <math.h>

#define PI_F 3.14159265f
typedef struct { float x, y, z, yaw, open, s; } g_t;

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

/* from a seed on a shaft: fill g with a centred across-grasp; return 0 if it does not look like a shaft */
static int fit(const vr_frame_t *f, float sx, float sy, g_t *g)
{
    float z0 = vs_z(f, sx, sy), cx, cy, best = 1e9f, ay = 0;
    if (z0 < f->zfloor + 0.030f) return 0;
    for (int k = 0; k < 18; k++) {                         /* narrowest direction = across the shaft */
        float y = k * PI_F / 18, w = vs_width(f, sx, sy, y, 0.015f, &cx, &cy);
        if (w > 0 && w < best) { best = w; ay = y; }
    }
    if (best > 0.08f) return 0;
    float ax = ay + PI_F / 2, px[2], py[2];
    for (int r = 0; r < 2; r++) {                          /* refine the axis from two cross-section centres */
        for (int e = 0; e < 2; e++) {
            float d = e ? 0.04f : -0.04f, qx = sx + d * cosf(ax), qy = sy + d * sinf(ax);
            float w = vs_width(f, qx, qy, ay, 0.015f, &px[e], &py[e]);
            if (w < 0.025f || w > 0.075f) return 0;
        }
        ax = atan2f(py[1] - py[0], px[1] - px[0]); ay = ax + PI_F / 2;
        sx = 0.5f * (px[0] + px[1]); sy = 0.5f * (py[0] + py[1]);
    }
    float len = vs_width(f, sx, sy, ax, 0.015f, &cx, &cy);  /* ends of the shaft -> its middle */
    if (len < 0.12f || len > 0.34f) return 0;
    float w = vs_width(f, cx, cy, ay, 0.015f, &sx, &sy);
    if (w < 0.025f || w > 0.075f) return 0;
    float top = vs_z(f, sx, sy), cov = 0;
    for (int k = -5; k <= 5; k++) {                        /* something lying across it? */
        float h = vs_z(f, sx + k * 0.022f * cosf(ax), sy + k * 0.022f * sinf(ax)) - top;
        if (h > cov) cov = h;
    }
    float zt = top - 0.030f;
    if (zt < f->zfloor + 0.004f) zt = f->zfloor + 0.004f;
    static const float opens[3] = { 0.075f, 0.064f, 0.090f };
    static const float shifts[5] = { 0.f, 0.02f, -0.02f, 0.035f, -0.035f };
    for (int si = 0; si < 5; si++) for (int oi = 0; oi < 3; oi++) {
        float gx = sx + shifts[si] * cosf(ax), gy = sy + shifts[si] * sinf(ax), o = opens[oi];
        float h = 0.5f * o + 0.5f * VS_F_T, c = cosf(ay), s = sinf(ay);
        float f1 = vs_finger_floor(f, gx + h * c, gy + h * s, ay);
        float f2 = vs_finger_floor(f, gx - h * c, gy - h * s, ay);
        if (f1 > zt - 0.003f || f2 > zt - 0.003f) continue;
        float ya = ay; while (ya > PI_F) ya -= PI_F; while (ya < 0) ya += PI_F;
        g->x = gx; g->y = gy; g->z = zt; g->yaw = ya; g->open = o;
        g->s = 10.f * (top - f->zfloor) - 20.f * (cov > 0.015f ? cov : 0) - 3.f * fabsf(shifts[si])
               - 2.f * fabsf(w - 0.044f);
        return 1;
    }
    return 0;
}

static void put(const vr_frame_t *f, vr_plan_t *out, float x, float y, float z, float yaw, float o, int nudge)
{
    vr_attempt_t *a = &out->a[out->n++];
    a->tool = VS_FINGERS; a->nudge_first = (uint8_t)nudge; a->dwell_ms = 500;
    a->x = clampf(x, f->tx0 + 0.005f, f->tx1 - 0.005f); a->y = clampf(y, f->ty0 + 0.005f, f->ty1 - 0.005f);
    a->z = clampf(z, f->zfloor + 0.002f, f->zfloor + 0.29f); a->yaw = yaw;
    a->open = clampf(o, 0.03f, VS_F_MAXOPEN); a->approach_speed = 0.25f; a->press_mm = 0;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *cands, int ncand, vr_plan_t *out)
{
    g_t gs[24]; int ng = 0;
    float sx[160], sy[160]; int ns = 0;
    float hx, hy, hz; vs_highest(f, &hx, &hy, &hz); sx[ns] = hx; sy[ns++] = hy;
    for (int i = 0; i < ncand && ns < 60; i++) { sx[ns] = cands[i].x; sy[ns++] = cands[i].y; }
    for (float x = f->tx0 + 0.02f; x < f->tx1 - 0.01f && ns < 160; x += 0.04f)
        for (float y = f->ty0 + 0.02f; y < f->ty1 - 0.01f && ns < 160; y += 0.04f)
            if (vs_z(f, x, y) > f->zfloor + 0.035f) { sx[ns] = x; sy[ns++] = y; }
    for (int i = 0; i < ns; i++) {
        g_t g; if (!fit(f, sx[i], sy[i], &g)) continue;
        int dup = -1;
        for (int q = 0; q < ng; q++) if (hypotf(gs[q].x - g.x, gs[q].y - g.y) < 0.04f) dup = q;
        if (dup >= 0) { if (g.s > gs[dup].s) gs[dup] = g; continue; }
        if (ng < 24) gs[ng++] = g;
    }
    out->n = 0;
    for (int k = 0; k < 4 && k < ng; k++) {                /* best first */
        int b = k;
        for (int q = k + 1; q < ng; q++) if (gs[q].s > gs[b].s) b = q;
        g_t t = gs[k]; gs[k] = gs[b]; gs[b] = t;
        put(f, out, gs[k].x, gs[k].y, gs[k].z, gs[k].yaw, gs[k].open, 0);
    }
    const char *m = out->n ? "fingers across shaft, centred" : "built-in fingers";
    if (out->n == 0) {                                     /* nothing fitted: built-in finger pairs, else stir */
        for (int i = 0; i < ncand && out->n < 3; i++)
            if (cands[i].tool == VS_FINGERS && cands[i].open < 0.10f)
                put(f, out, cands[i].x, cands[i].y, cands[i].z, cands[i].yaw, cands[i].open, 0);
        if (out->n == 0) { put(f, out, hx, hy, hz - 0.03f, 0, 0.075f, f->pass == 0); m = "stir"; }
    }
    for (int i = 0; m[i] && i < 63; i++) { out->note[i] = m[i]; out->note[i + 1] = 0; }
    return out->n;
}
