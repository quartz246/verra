/* parts_bag_v1 - porous bag of loose parts: the cup leaks through the fabric, so use the fingers.
 * Grip across the thick (parts) end of the topmost bags: that end is the local height maximum and holds the
 * centre of mass, so the jaw sits on it and the bag does not twist out. Closing direction = narrowest width
 * there (must fit the 110 mm jaw), jaw centred on the width midpoint, tips as low as the neighbours allow.
 */
#include "../common/verra_skill.h"
#include <math.h>
#include <string.h>

#define NK 12
typedef struct { float x, y, z, yaw, open, zt, s; } g_t;

static float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }

static int finger_grasp(const vr_frame_t *f, float x, float y, g_t *g)
{
    float top = vs_z(f, x, y), best = 1e9f;
    if (top < f->zfloor + 0.015f) return 0;
    for (int k = 0; k < 12; k++) {
        float yaw = (float)k * 3.14159265f / 12.f, cx, cy;
        float d = clampf(0.5f * (top - f->zfloor), 0.012f, 0.025f);
        float w = vs_width(f, x, y, yaw, d, &cx, &cy);
        if (w < 0.035f || w > 0.096f) continue;
        float t = vs_z(f, cx, cy);
        if (t < top - 0.012f) continue;                        /* midpoint fell off the lump */
        float open = fminf(VS_F_MAXOPEN, w + 0.014f);
        float ox = cosf(yaw) * (0.5f * open + 0.5f * VS_F_T), oy = sinf(yaw) * (0.5f * open + 0.5f * VS_F_T);
        float ff = fmaxf(vs_finger_floor(f, cx + ox, cy + oy, yaw), vs_finger_floor(f, cx - ox, cy - oy, yaw));
        float zt = fmaxf(t - d, ff + 0.004f);
        zt = fmaxf(zt, f->zfloor + 0.004f);
        if (zt > t - 0.010f) continue;                         /* no room beside it for the fingers */
        float s = w + 2.f * (zt - (t - d));                    /* narrow and deep grips first */
        if (s < best) {
            best = s; g->x = cx; g->y = cy; g->z = t; g->yaw = yaw; g->open = open; g->zt = zt;
        }
    }
    return best < 1e8f;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    float px[NK], py[NK], pz[NK]; int np = 0;
    const int st = 3, r = 8;
    memset(out, 0, sizeof(*out));
    /* local height maxima (thick ends of bags), keep the NK highest */
    for (int j = r; j < f->h - r; j += st)
        for (int i = r; i < f->w - r; i += st) {
            float z = f->z[j * f->w + i];
            if (!(z > f->zfloor + 0.015f)) continue;
            int ok = 1;
            for (int b = -r; b <= r && ok; b += 2)
                for (int a = -r; a <= r; a += 2)
                    if (f->z[(j + b) * f->w + i + a] > z + 0.001f) { ok = 0; break; }
            if (!ok) continue;
            float x = f->x0 + (i + 0.5f) * f->res, y = f->y0 + (j + 0.5f) * f->res;
            int dup = 0;
            for (int q = 0; q < np; q++) if (hypotf(px[q] - x, py[q] - y) < 0.04f) { dup = 1; break; }
            if (dup) continue;
            if (np < NK) { px[np] = x; py[np] = y; pz[np] = z; np++; }
            else {
                int lo = 0; for (int q = 1; q < NK; q++) if (pz[q] < pz[lo]) lo = q;
                if (z > pz[lo]) { px[lo] = x; py[lo] = y; pz[lo] = z; }
            }
        }
    g_t g[NK]; int ng = 0;
    for (int q = 0; q < np; q++) {
        g_t t;
        if (!finger_grasp(f, px[q], py[q], &t)) continue;
        t.s = 3.f * (t.z - f->zfloor) - 2.f * t.open;          /* top of the pile, then the narrower grip */
        g[ng++] = t;
    }
    float mx = 0.004f, my = 0.004f;
    for (int k = 0; k < 4 && out->n < 4; k++) {
        int bi = -1;
        for (int q = 0; q < ng; q++) {
            if (g[q].s < -1e8f) continue;
            int near = 0;
            for (int p = 0; p < out->n; p++)
                if (hypotf(out->a[p].x - g[q].x, out->a[p].y - g[q].y) < 0.05f) near = 1;
            if (near) continue;
            if (bi < 0 || g[q].s > g[bi].s) bi = q;
        }
        if (bi < 0) break;
        vr_attempt_t *a = &out->a[out->n++];
        a->tool = VS_FINGERS; a->dwell_ms = 500; a->approach_speed = 0.25f;
        a->x = clampf(g[bi].x, f->tx0 + mx, f->tx1 - mx); a->y = clampf(g[bi].y, f->ty0 + my, f->ty1 - my);
        a->z = clampf(g[bi].zt, f->zfloor + 0.001f, f->zfloor + 0.299f);
        a->yaw = g[bi].yaw; a->open = g[bi].open;
        g[bi].s = -1e9f;
    }
    const char *m = "fingers across the parts end";
    if (out->n == 0) {
        if (f->pass == 0) {                                    /* nothing fits: stir, re-plan on new frame */
            float x, y, z; vs_highest(f, &x, &y, &z);
            vr_attempt_t *a = &out->a[out->n++];
            a->tool = VS_FINGERS; a->nudge_first = 1; a->dwell_ms = 500; a->approach_speed = 0.25f;
            a->x = clampf(x, f->tx0 + mx, f->tx1 - mx); a->y = clampf(y, f->ty0 + my, f->ty1 - my);
            a->z = clampf(z - 0.02f, f->zfloor + 0.001f, f->zfloor + 0.299f); a->yaw = 0; a->open = 0.10f;
            m = "nothing fits: nudge";
        } else {                                               /* last resort: built-in fingers, then cup */
            for (int t = VS_FINGERS; t >= VS_SUCTION && out->n < 3; t--)
                for (int i = 0; i < n && out->n < 3; i++) {
                    if (c[i].tool != t) continue;
                    vr_attempt_t *a = &out->a[out->n++];
                    a->tool = c[i].tool; a->dwell_ms = 500; a->approach_speed = 0.25f;
                    a->x = clampf(c[i].x, f->tx0 + mx, f->tx1 - mx); a->y = clampf(c[i].y, f->ty0 + my, f->ty1 - my);
                    a->z = clampf(c[i].z, f->zfloor + 0.001f, f->zfloor + 0.299f);
                    a->yaw = c[i].yaw; a->open = clampf(c[i].open, 0.f, VS_F_MAXOPEN);
                    a->press_mm = t == VS_SUCTION ? 8.f : 0.f;
                }
            m = "fallback: built-in candidates";
        }
    }
    for (int i = 0; m[i] && i < 63; i++) { out->note[i] = m[i]; out->note[i + 1] = 0; }
    return out->n;
}
