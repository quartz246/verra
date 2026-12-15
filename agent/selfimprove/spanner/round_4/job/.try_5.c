/* spanner_v4: v3 + when the head end is unclear, do not grasp at the middle (~4% hold in the sim): plan the
 * CoM grasp from BOTH ends as two attempts. (Gate: 148 mm from the shank end -> 4% first try; 195 stays.)
 * After a first miss the frame is stale (the item twisted/dropped): nudge + re-plan before try 2. If the best
 * grasp is not a fitting CoM grasp, nudge before try 1 instead (a nudge costs no try). Max 2 nudges per line.
 * spanner_v3 (v2 with the CoM grasp switched on) - open-end spanner, 260 mm, 1.0 kg, lying flat. Fingers only (no face fits the 36 mm cup).
 * v1 found the head by sampling height 20 mm from each end - right in the open-end jaw slot, which reads as
 * floor, so the head was often guessed at the wrong end and the jaw closed ~46 mm off the centre of mass.
 * v2: head = end with the highest max height over a 3 x 6 grid of samples in its last 45 mm (jaw cheeks are
 * 25 mm tall, shank 11 mm); grasp measured from the SHANK end (the slot shortens the length at the head end);
 * if the head end is unclear, grasp at the middle. Tip height: low on the shank, where both fingers fit. */
#include "verra_skill.h"
#include <math.h>

#define COM_FROM_TAIL 0.195f   /* grasp point from the plain shank end, m (first try: 130 -> 4%, 148/150 -> 4-8%, 195 -> 69%) */
#define SHIFT 1              /* 1: grasp at the estimated CoM, 0: at the traced middle */
#define MOVE 1               /* 0: keep the built-in's grasp point along the item (only centre across) */

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

typedef struct { float x, y, z, yaw, open, s; int q; } g_t;   /* q: 1 = CoM grasp that fits */

static float endmax(const vr_frame_t *f, float ex, float ey, float ax, float ay)
{   /* (ex,ey) = end point, (ax,ay) = unit vector pointing inward */
    float m = -1e9f, px = -ay, py = ax;
    for (int i = 0; i < 6; i++) {
        float d = -0.004f + 0.0085f * i;
        for (int k = -1; k <= 1; k++) {
            float z = vs_z(f, ex + ax * d + px * 0.011f * k, ey + ay * d + py * 0.011f * k);
            if (z > m) m = z;
        }
    }
    return m;
}

static int eval(const vr_frame_t *f, const vr_cand_t *c, g_t *g, int alt)
{   /* alt = 1: the other head-end hypothesis (only when the head end is unclear) */
    float x = c->x, y = c->y, yaw = c->yaw, cx, cy, best = 1e9f, by = yaw;
    for (int k = -3; k <= 3; k++) {                      /* axis: yaw with the narrowest cross width */
        float w = vs_width(f, x, y, yaw + 0.08f * k, 0.006f, &cx, &cy);
        if (w > 0.010f && w < best) { best = w; by = yaw + 0.08f * k; }
    }
    if (best > 0.2f) return 0;
    yaw = by;
    if (vs_width(f, x, y, yaw, 0.006f, &cx, &cy) > 0.010f) { x = cx; y = cy; }
    float ax = -sinf(yaw), ay = cosf(yaw);               /* along the item */
    float tp[2];                                         /* trace the item both ways, cross-section by cross-section */
    for (int sd = 0; sd < 2; sd++) {
        float sg = sd ? -1.f : 1.f, last = 0; int miss = 0;
        for (int i = 1; i < 80 && miss < 2; i++) {       /* end = 2 steps (8 mm) without a shank-like section */
            float t = sg * 0.004f * i, qx = x + ax * t, qy = y + ay * t, ux, uy;
            float w = vs_width(f, qx, qy, yaw, 0.005f, &ux, &uy);
            float dev = (ux - qx) * cosf(yaw) + (uy - qy) * sinf(yaw);
            if (w > 0.012f && w < 0.045f && fabsf(dev) < 0.012f) { last = t; miss = 0; }
            else miss++;
        }
        tp[sd] = last;
    }
    float L = tp[0] - tp[1] + 0.004f, mx = x + ax * 0.5f * (tp[0] + tp[1]), my = y + ay * 0.5f * (tp[0] + tp[1]);
    float s = 0; int q = 1;
    if (!MOVE) L = 0;
    if (L > 0.215f && L < 0.30f) {
        float h = 0.5f * L;
        float za = endmax(f, mx + ax * h, my + ay * h, -ax, -ay);
        float zb = endmax(f, mx - ax * h, my - ay * h, ax, ay);
        float e = za - zb;                               /* >0: head at +axis end */
        int clear = fabsf(e) > 0.006f;
        if (clear && alt) return 0;
        float sg = e >= 0 ? 1.f : -1.f;
        if (alt) sg = -sg;
        float tx = mx - sg * h * ax, ty = my - sg * h * ay;   /* plain shank end */
        float off = (L < 0.275f) ? COM_FROM_TAIL : (h + 0.065f);   /* head-side of the middle */
        x = tx + sg * off * ax; y = ty + sg * off * ay;
        if (SHIFT == 0) { x = mx; y = my; }
        s += clear ? 1.3f : (alt ? 0.2f : 0.5f);
    } else { if (alt) return 0; s -= 0.3f; q = 0; }
    float w = vs_width(f, x, y, yaw, 0.006f, &cx, &cy); /* centre across the shank */
    if (w > 0.010f && w < 0.06f) { x = cx; y = cy; } else w = best;
    if (w > 0.032f) { s -= 0.6f; q = 0; }                         /* head or two items */
    float open = clampf(w + 0.028f, 0.045f, VS_F_MAXOPEN);
    float top = vs_z(f, x, y);
    float z = top - 0.006f;                             /* tips 6 mm below the shank top: inside its side
                                                           whether the shank lies on the floor or sits raised */
    float ox = cosf(yaw) * (0.5f * open + 0.5f * VS_F_T), oy = sinf(yaw) * (0.5f * open + 0.5f * VS_F_T);
    float f1 = vs_finger_floor(f, x + ox, y + oy, yaw), f2 = vs_finger_floor(f, x - ox, y - oy, yaw);
    float ff = f1 > f2 ? f1 : f2;
    if (z < ff + 0.003f) z = ff + 0.003f;
    if (z > top - 0.003f) { s -= 0.8f; q = 0; }                   /* fingers cannot get below the top edge */
    z = clampf(z, f->zfloor + 0.003f, f->zfloor + 0.29f);
    g->x = x; g->y = y; g->z = z; g->yaw = yaw; g->open = open; g->q = q;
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
    g_t g[2 * VS_MAX_CANDS]; int ok[2 * VS_MAX_CANDS], used[2 * VS_MAX_CANDS];
    out->n = 0;
    if (n > VS_MAX_CANDS) n = VS_MAX_CANDS;
    if (n < 0) n = 0;
    for (int i = 0; i < 2 * n; i++) {
        used[i] = 0;
        ok[i] = (c[i >> 1].tool == VS_FINGERS) && eval(f, &c[i >> 1], &g[i], i & 1);
    }
    int q0 = 0, nud = 0;                               /* q0: first attempt is a fitting CoM grasp */
    if (f->state) { if (f->pass == 0) f->state[0] = 0; nud = f->state[0]; }
    int can = f->state ? nud < 2 : f->pass == 0;       /* up to 2 nudges per line */
    while (out->n < 5) {
        int b = -1; float bs = -1e9f;
        for (int i = 0; i < 2 * n; i++) {
            if (!ok[i] || used[i]) continue;
            float s = g[i].s;
            for (int q = 0; q < out->n; q++)
                if (hypotf(out->a[q].x - g[i].x, out->a[q].y - g[i].y) < 0.04f) s -= 5.f;
            if (s > bs) { bs = s; b = i; }
        }
        if (b < 0 || bs < -3.f) break;
        used[b] = 1;
        if (out->n == 0) q0 = g[b].q;
        put(f, out, g[b].x, g[b].y, g[b].z, g[b].yaw, g[b].open, 0);
    }
    for (int i = 0; i < n && out->n < 6; i++)          /* raw built-in finger pairs as a last resort */
        if (c[i].tool == VS_FINGERS && !used[2 * i] && !used[2 * i + 1] && c[i].open < 0.08f) {
            int dup = 0;
            for (int q = 0; q < out->n; q++)
                if (hypotf(out->a[q].x - c[i].x, out->a[q].y - c[i].y) < 0.03f) dup = 1;
            if (!dup) put(f, out, c[i].x, c[i].y, c[i].z, c[i].yaw, c[i].open, 0);
        }
    if (out->n == 0) {                                 /* never answer empty */
        float x, y, z; vs_highest(f, &x, &y, &z);
        put(f, out, x, y, z - 0.006f, 0.f, 0.055f, 0);
    }
    /* keep the whole list: after a nudge the rest is re-planned anyway; if a nudge is refused, it still runs */
    if (can && !q0) {                                  /* no CoM grasp in view: stir first, spend no try */
        out->a[0].nudge_first = 1; nud++;
    } else if (can && out->n >= 2) {                   /* a miss disturbs the pile: re-look before try 2 */
        out->a[1].nudge_first = 1; nud++;
    }
    if (f->state) f->state[0] = (uint8_t)nud;
    const char *msg = "fingers at CoM, head by jaw-cheek height";
    int i = 0;
    for (; msg[i] && i < 63; i++) out->note[i] = msg[i];
    out->note[i] = 0;
    return out->n;
}
