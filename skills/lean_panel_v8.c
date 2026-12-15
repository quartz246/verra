/* lean_panel_v8 - sheet panels (240x170x9 mm, 1 kg) leaning against the tote wall or each other.
 * Field: finger pinches across the top edge hold when the jaw is square to the edge and the edge is one panel
 * (narrow); the built-in finger yaws come in 11 deg steps and are often 20+ deg off the edge, and wide edges
 * (two panels together / steep lean) never held at >= 89 mm opening. v7 also retried the same edge up to 10 times.
 * Plan: square each candidate's jaw to the edge with the height map (smallest width over yaw), keep narrow single
 * edges, slide to the panel's middle, at most 2 tries per edge, then flat-lying panels by suction at the centroid;
 * if no good edge is in view on the first look, nudge instead of burning tries.
 */
#include "../common/verra_skill.h"
#include <math.h>

#define NPRE 16
typedef struct { float x, y, z, yaw, open, w, s; } pk_t;

static int inside(const vr_frame_t *f, float x, float y)
{
    return x > f->tx0 + 0.006f && x < f->tx1 - 0.006f && y > f->ty0 + 0.006f && y < f->ty1 - 0.006f;
}
static float lmax(const vr_frame_t *f, float x, float y)   /* local top over a 5x5 px window */
{
    float m = -1e9f;
    for (int dj = -2; dj <= 2; dj++)
        for (int di = -2; di <= 2; di++) { float z = vs_z(f, x + di * f->res, y + dj * f->res); if (z > m) m = z; }
    return m;
}
static float clampz(const vr_frame_t *f, float z)
{
    if (z < f->zfloor + 0.002f) z = f->zfloor + 0.002f;
    if (z > f->zfloor + 0.298f) z = f->zfloor + 0.298f;
    return z;
}
static int fits(const vr_frame_t *f, float x, float y, float yaw, float open, float z)
{
    float h = 0.5f * open + 0.5f * VS_F_T, ux = cosf(yaw), uy = sinf(yaw);
    if (!inside(f, x + ux * h, y + uy * h) || !inside(f, x - ux * h, y - uy * h)) return 0;
    return vs_finger_floor(f, x + ux * h, y + uy * h, yaw) <= z - 0.003f &&
           vs_finger_floor(f, x - ux * h, y - uy * h, yaw) <= z - 0.003f;
}
static void add(vr_plan_t *o, int tool, int nudge, float x, float y, float z, float yaw, float open)
{
    vr_attempt_t *a = &o->a[o->n++];
    a->tool = (uint8_t)tool; a->nudge_first = (uint8_t)nudge; a->dwell_ms = tool == VS_FINGERS ? 500 : 400;
    a->x = x; a->y = y; a->z = z; a->yaw = yaw; a->open = open;
    a->approach_speed = 0.2f; a->press_mm = tool == VS_SUCTION ? 8.f : 0.f;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    int pre[NPRE], np = 0, used[VS_MAX_CANDS] = {0};
    pk_t pk[NPRE];
    if (n > VS_MAX_CANDS) n = VS_MAX_CANDS;
    if (n < 0) n = 0;
    out->n = 0;
    /* preselect the most promising finger candidates (bounded work) */
    for (np = 0; np < NPRE; np++) {
        int b = -1; float bs = -1e9f;
        for (int i = 0; i < n; i++) {
            if (used[i] || c[i].tool != VS_FINGERS || !inside(f, c[i].x, c[i].y)) continue;
            float s = c[i].score + 3.f * (c[i].z - f->zfloor) - 5.f * c[i].open;
            if (s > bs) { bs = s; b = i; }
        }
        if (b < 0) break;
        used[b] = 1; pre[np] = b;
    }
    /* square the jaw to the edge, measure the edge, slide to the panel middle */
    for (int k = 0; k < np; k++) {
        const vr_cand_t *b = &c[pre[k]];
        float cx, cy, w0 = vs_width(f, b->x, b->y, b->yaw, 0.02f, &cx, &cy);
        float by = b->yaw, bw = w0 > 0.f ? w0 : 1.f;
        for (int d = -4; d <= 4; d++) {
            if (d == 0) continue;
            float yw = b->yaw + d * 0.05f;
            float w = vs_width(f, b->x, b->y, yw, 0.02f, &cx, &cy);
            if (w > 0.f && w < bw) { bw = w; by = yw; }
        }
        if (w0 > 0.f && bw > 0.9f * w0) { by = b->yaw; bw = w0; }   /* only re-aim on a clear gain */
        float open = b->open;
        if (by != b->yaw && !fits(f, b->x, b->y, by, open, b->z)) { by = b->yaw; if (w0 > 0.f) bw = w0; }
        pk_t *p = &pk[k];
        p->yaw = by; p->w = bw; p->x = b->x; p->y = b->y; p->z = b->z;
        p->open = open;
        float ay = by + 1.5707963f, mx, my;
        float len = vs_width(f, p->x, p->y, ay, 0.02f, &mx, &my);
        if (len > 0.08f && len < 0.27f && hypotf(mx - p->x, my - p->y) < 0.12f && inside(f, mx, my)) {
            float dz = lmax(f, mx, my) - lmax(f, p->x, p->y);
            if (dz > 0.02f) dz = 0.02f;
            if (dz < -0.02f) dz = -0.02f;
            if (fits(f, mx, my, by, open, p->z + dz)) { p->x = mx; p->y = my; p->z += dz; }
        }
        p->s = b->score + 3.f * (p->z - f->zfloor) - 10.f * p->w - 30.f * b->open;
        if (b->open > 0.069f) p->s -= 1.5f;              /* wide: likely two panels or a slant */
        if (b->open > 0.087f || b->open < 0.02f) p->s = -1e8f;   /* never held in the field */
    }
    /* pick: narrow single edges first, at most 2 tries per edge */
    int taken[NPRE] = {0};
    int nfa = f->pass ? 4 : 3;
    for (int r = 0; r < nfa && out->n < nfa; r++) {
        int b = -1; float bs = -1e9f;
        for (int k = 0; k < np; k++) {
            if (taken[k] || pk[k].s < -1e7f) continue;
            float s = pk[k].s; int same = 0;
            for (int q = 0; q < out->n; q++) {
                float ex = pk[k].x - out->a[q].x, ey = pk[k].y - out->a[q].y;
                float ux = cosf(out->a[q].yaw), uy = sinf(out->a[q].yaw);
                if (fabsf(ex * ux + ey * uy) < 0.02f && hypotf(ex, ey) < 0.25f) same++;
            }
            if (same >= 2) continue;
            s -= 1.f * same;
            if (s > bs) { bs = s; b = k; }
        }
        if (b < 0) break;
        taken[b] = 1;
        add(out, VS_FINGERS, 0, pk[b].x, pk[b].y, clampz(f, pk[b].z), pk[b].yaw, pk[b].open);
    }
    /* panels lying flat: suction near the patch centroid (centre of mass) */
    for (int k = 0; k < (f->pass ? 2 : 1) && out->n < VS_MAX_ATTEMPTS - 1; k++) {
        int b = -1; float bs = -1e9f;
        for (int i = 0; i < n; i++) {
            if (c[i].tool != VS_SUCTION || !inside(f, c[i].x, c[i].y)) continue;
            if (vs_slope_deg(f, c[i].x, c[i].y) > 12.f || vs_rough_mm(f, c[i].x, c[i].y) > 2.5f) continue;
            int dup = 0;
            for (int q = 0; q < out->n; q++) if (hypotf(out->a[q].x - c[i].x, out->a[q].y - c[i].y) < 0.05f) dup = 1;
            if (dup) continue;
            float s = c[i].score + 2.f * vs_edge_dist(f, c[i].x, c[i].y);
            if (s > bs) { bs = s; b = i; }
        }
        if (b < 0) break;
        float x = c[b].x, y = c[b].y;
        vs_patch_t pt;
        if (vs_patch(f, x, y, &pt) && pt.area_m2 > 0.02f && inside(f, pt.cx, pt.cy) &&
            vs_slope_deg(f, pt.cx, pt.cy) < 12.f && vs_rough_mm(f, pt.cx, pt.cy) < 2.5f) { x = pt.cx; y = pt.cy; }
        add(out, VS_SUCTION, 0, x, y, clampz(f, vs_cup_z(f, x, y)), 0.f, 0.f);
    }
    while (f->pass && out->n < VS_MAX_ATTEMPTS) {    /* after a nudge: the rest, narrowest first, not repeated */
        int b = -1; float bo = 1.f;
        for (int k = 0; k < np; k++) {
            if (taken[k] || c[pre[k]].open >= bo) continue;
            int dup = 0;
            for (int q = 0; q < out->n; q++) if (hypotf(out->a[q].x - pk[k].x, out->a[q].y - pk[k].y) < 0.03f) dup = 1;
            if (!dup) { bo = c[pre[k]].open; b = k; }
        }
        if (b < 0) break;
        taken[b] = 1;
        add(out, VS_FINGERS, 0, pk[b].x, pk[b].y, clampz(f, pk[b].z), pk[b].yaw, pk[b].open);
    }
    if (f->pass == 0 && out->n < VS_MAX_ATTEMPTS) {  /* first look exhausted: stir, then plan again */
        float x, y, z; vs_highest(f, &x, &y, &z);
        if (!inside(f, x, y)) { x = 0.5f * (f->tx0 + f->tx1); y = 0.5f * (f->ty0 + f->ty1); }
        add(out, VS_FINGERS, 1, x, y, clampz(f, z), 0.f, 0.06f);
    }
    const char *m = "fingers square across one top edge, centred";
    int i = 0;
    for (; m[i] && i < 63; i++) out->note[i] = m[i];
    out->note[i] = 0;
    return out->n;
}
