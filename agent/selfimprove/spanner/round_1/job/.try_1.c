/* spanner_v1 - open-end spanner, 260 mm, 1.0 kg, lying flat.
 * The 36 mm cup fits on no face (shank 25 mm, head 30 mm): fingers only. A 1 kg bar twists out unless the jaw
 * closes on its centre of mass, which sits ~23 mm from the middle toward the head (head 40x30x25 on a 220x25x11
 * shank). For each built-in finger pair: refine the item axis (narrowest width), measure the item's length
 * along that axis, find the head end (taller/wider), move the grasp to the centre of mass, re-centre across the
 * shank, pick a tip height the fingers can reach, top of the pile first. */
#include "verra_skill.h"
#include <math.h>

#define COM_OFF 0.023f

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

typedef struct { float x, y, z, yaw, open, s; } g_t;

static int eval(const vr_frame_t *f, const vr_cand_t *c, g_t *g)
{
    float x = c->x, y = c->y, yaw = c->yaw, cx, cy, best = 1e9f, by = yaw;
    for (int k = -3; k <= 3; k++) {                      /* axis: yaw with the narrowest cross width */
        float w = vs_width(f, x, y, yaw + 0.08f * k, 0.006f, &cx, &cy);
        if (w > 0.010f && w < best) { best = w; by = yaw + 0.08f * k; }
    }
    if (best > 0.2f) return 0;
    yaw = by;
    float ax = -sinf(yaw), ay = cosf(yaw);               /* along the item */
    float L = -1, mx = x, my = y, bl = 1e9f;
    float drops[2] = { 0.006f, 0.f };
    for (int d = 0; d < 2; d++) {
        float lx, ly, l = vs_width(f, x, y, yaw + 1.5707963f, drops[d], &lx, &ly);
        if (l > 0 && fabsf(l - 0.26f) < bl) { bl = fabsf(l - 0.26f); L = l; mx = lx; my = ly; }
    }
    float s = 0;
    int full = (L > 0.215f && L < 0.31f);
    if (full) {
        float h = 0.5f * L - 0.02f, wa, wb, d1, d2;
        float za = vs_z(f, mx + ax * h, my + ay * h), zb = vs_z(f, mx - ax * h, my - ay * h);
        wa = vs_width(f, mx + ax * h, my + ay * h, yaw, 0.006f, &d1, &d2);
        wb = vs_width(f, mx - ax * h, my - ay * h, yaw, 0.006f, &d1, &d2);
        if (wa < 0) wa = 0.025f;
        if (wb < 0) wb = 0.025f;
        float e = (za - zb) + 0.6f * (wa - wb);          /* >0: head at +axis end */
        float sg = e > 0 ? 1.f : -1.f;
        x = mx + sg * COM_OFF * ax; y = my + sg * COM_OFF * ay;
        s += 1.0f + (fabsf(e) > 0.006f ? 0.3f : 0.f);
    } else {
        s -= 0.3f;
    }
    float w = vs_width(f, x, y, yaw, 0.006f, &cx, &cy); /* centre across the shank */
    if (w > 0.010f && w < 0.06f) { x = cx; y = cy; } else w = best;
    if (w > 0.034f) s -= 0.6f;                          /* head or two items */
    float open = clampf(w + 0.030f, 0.045f, VS_F_MAXOPEN);
    float top = vs_z(f, x, y), z = -1;
    float ox = cosf(yaw) * (0.5f * open + 0.5f * VS_F_T), oy = sinf(yaw) * (0.5f * open + 0.5f * VS_F_T);
    float f1 = vs_finger_floor(f, x + ox, y + oy, yaw), f2 = vs_finger_floor(f, x - ox, y - oy, yaw);
    float ff = f1 > f2 ? f1 : f2;
    float tries[3] = { 0.006f, 0.004f, 0.009f };
    for (int k = 0; k < 3 && z < 0; k++)
        if (ff <= top - tries[k] - 0.003f) z = top - tries[k];
    if (z < 0) { z = top - 0.005f; s -= 0.8f; }
    z = clampf(z, f->zfloor + 0.002f, f->zfloor + 0.29f);
    float m = 0.004f;
    g->x = clampf(x, f->tx0 + m, f->tx1 - m); g->y = clampf(y, f->ty0 + m, f->ty1 - m);
    g->z = z; g->yaw = yaw; g->open = open;
    g->s = s + 4.f * (top - f->zfloor) + 0.3f * c->score;
    return 1;
}

static void put(const vr_frame_t *f, vr_plan_t *out, float x, float y, float z, float yaw, float open, int nudge)
{
    vr_attempt_t *a = &out->a[out->n++];
    float m = 0.004f;
    a->tool = VS_FINGERS; a->nudge_first = (uint8_t)nudge; a->dwell_ms = 500;
    a->x = clampf(x, f->tx0 + m, f->tx1 - m); a->y = clampf(y, f->ty0 + m, f->ty1 - m);
    a->z = clampf(z, f->zfloor + 0.002f, f->zfloor + 0.29f);
    a->yaw = yaw; a->open = clampf(open, 0.02f, VS_F_MAXOPEN);
    a->approach_speed = 0.2f; a->press_mm = 0;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    g_t g[VS_MAX_CANDS]; int ok[VS_MAX_CANDS], used[VS_MAX_CANDS];
    out->n = 0;
    if (n > VS_MAX_CANDS) n = VS_MAX_CANDS;
    if (n < 0) n = 0;
    for (int i = 0; i < n; i++) {
        used[i] = 0;
        ok[i] = (c[i].tool == VS_FINGERS) && eval(f, &c[i], &g[i]);
    }
    while (out->n < 4) {
        int b = -1; float bs = -1e9f;
        for (int i = 0; i < n; i++) {
            if (!ok[i] || used[i]) continue;
            float s = g[i].s;
            for (int q = 0; q < out->n; q++)
                if (hypotf(out->a[q].x - g[i].x, out->a[q].y - g[i].y) < 0.04f) s -= 5.f;
            if (s > bs) { bs = s; b = i; }
        }
        if (b < 0 || bs < -3.f) break;
        used[b] = 1;
        put(f, out, g[b].x, g[b].y, g[b].z, g[b].yaw, g[b].open, 0);
    }
    for (int i = 0; i < n && out->n < 5; i++)          /* raw built-in finger pairs as a last resort */
        if (c[i].tool == VS_FINGERS && !used[i] && c[i].open < 0.08f) {
            int dup = 0;
            for (int q = 0; q < out->n; q++)
                if (hypotf(out->a[q].x - c[i].x, out->a[q].y - c[i].y) < 0.03f) dup = 1;
            if (!dup) put(f, out, c[i].x, c[i].y, c[i].z, c[i].yaw, c[i].open, 0);
        }
    if (out->n == 0 && f->pass == 0) {
        float x, y, z; vs_highest(f, &x, &y, &z);
        put(f, out, x, y, z - 0.006f, 0.f, 0.055f, 1);
    }
    const char *msg = "fingers across shank at CoM";
    int i = 0;
    for (; msg[i] && i < 63; i++) out->note[i] = msg[i];
    out->note[i] = 0;
    return out->n;
}
