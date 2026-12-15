/* lean_panel_v1 - sheet panels (240x170x9 mm, 1 kg) leaning against the tote wall or each other.
 * The faces stand steep (suction cup slides / cannot seal; field: 11 of 58 suction tries held) and the top edge is
 * 9 mm thick, narrower than the 36 mm cup. The fingers can pinch ACROSS the top edge (yaw perpendicular to the
 * panel face): field data 23/30 held when the opening was narrow (one panel), 5/16 when wide (two panels / slanted).
 * Plan: finger candidates only, narrow first, top of the pile first, slid along the edge to the panel's middle so
 * the 1 kg panel hangs from its centre of mass instead of twisting out; spread the tries; suction only as a last
 * resort on near-flat spots; nudge if nothing usable is in view.
 */
#include "../common/verra_skill.h"
#include <math.h>

static float lmax(const vr_frame_t *f, float x, float y)   /* local top over a 5x5 px window (bounded) */
{
    float m = -1e9f;
    for (int dj = -2; dj <= 2; dj++)
        for (int di = -2; di <= 2; di++) {
            float z = vs_z(f, x + di * f->res, y + dj * f->res);
            if (z > m) m = z;
        }
    return m;
}

static int inside(const vr_frame_t *f, float x, float y)
{
    return x > f->tx0 + 0.005f && x < f->tx1 - 0.005f && y > f->ty0 + 0.005f && y < f->ty1 - 0.005f;
}

static void set_note(vr_plan_t *out, const char *m)
{
    int i = 0;
    for (; m[i] && i < 63; i++) out->note[i] = m[i];
    out->note[i] = 0;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    int used[VS_MAX_CANDS] = {0};
    if (n > VS_MAX_CANDS) n = VS_MAX_CANDS;
    out->n = 0;
    float zmin = f->zfloor + 0.002f, zmax = f->zfloor + 0.298f;

    for (int k = 0; k < 5 && out->n < VS_MAX_ATTEMPTS; k++) {
        int best = -1; float bs = -1e9f;
        for (int i = 0; i < n; i++) {
            if (used[i] || c[i].tool != VS_FINGERS || !inside(f, c[i].x, c[i].y)) continue;
            if (c[i].open > 0.105f || c[i].open < 0.02f) continue;
            float s = c[i].score + 3.f * (c[i].z - f->zfloor);
            if (c[i].open > 0.068f) s -= 1.5f;                       /* wide: likely two panels or a slant */
            for (int q = 0; q < out->n; q++)
                if (hypotf(out->a[q].x - c[i].x, out->a[q].y - c[i].y) < 0.04f) s -= 1.f;
            if (s > bs) { bs = s; best = i; }
        }
        if (best < 0) break;
        used[best] = 1;
        const vr_cand_t *b = &c[best];
        float x = b->x, y = b->y, z = b->z;
        /* slide along the top edge (perpendicular to the jaw) to the panel's middle */
        float ay = b->yaw + 1.5707963f, cx, cy;
        float len = vs_width(f, b->x, b->y, ay, 0.02f, &cx, &cy);
        if (len > 0.10f && len < 0.27f && hypotf(cx - b->x, cy - b->y) < 0.12f && inside(f, cx, cy)) {
            float dz = lmax(f, cx, cy) - lmax(f, b->x, b->y);
            if (dz > 0.02f) dz = 0.02f;
            if (dz < -0.02f) dz = -0.02f;
            float nz = z + dz, h = 0.5f * b->open + 0.5f * VS_F_T;
            float ux = cosf(b->yaw), uy = sinf(b->yaw);
            if (vs_finger_floor(f, cx + ux * h, cy + uy * h, b->yaw) <= nz - 0.003f &&
                vs_finger_floor(f, cx - ux * h, cy - uy * h, b->yaw) <= nz - 0.003f) {
                x = cx; y = cy; z = nz;
            }
        }
        if (z < zmin) z = zmin;
        if (z > zmax) z = zmax;
        vr_attempt_t *a = &out->a[out->n++];
        a->tool = VS_FINGERS; a->nudge_first = 0; a->dwell_ms = 500;
        a->x = x; a->y = y; a->z = z; a->yaw = b->yaw; a->open = b->open;
        a->approach_speed = 0.2f; a->press_mm = 0;
    }

    /* last resort: suction on spots that are really flat (a panel lying down) */
    for (int k = 0; k < 2 && out->n < VS_MAX_ATTEMPTS; k++) {
        int best = -1; float bs = -1e9f;
        for (int i = 0; i < n; i++) {
            if (used[i] || c[i].tool != VS_SUCTION || !inside(f, c[i].x, c[i].y)) continue;
            if (vs_slope_deg(f, c[i].x, c[i].y) > 12.f || vs_rough_mm(f, c[i].x, c[i].y) > 2.5f) continue;
            float s = c[i].score + 2.f * vs_edge_dist(f, c[i].x, c[i].y);
            if (s > bs) { bs = s; best = i; }
        }
        if (best < 0) break;
        used[best] = 1;
        float z = vs_cup_z(f, c[best].x, c[best].y);
        if (z < zmin) z = zmin;
        if (z > zmax) z = zmax;
        vr_attempt_t *a = &out->a[out->n++];
        a->tool = VS_SUCTION; a->nudge_first = 0; a->dwell_ms = 300;
        a->x = c[best].x; a->y = c[best].y; a->z = z; a->yaw = 0; a->open = 0;
        a->approach_speed = 0.2f; a->press_mm = 8.f;
    }

    if (out->n == 0 && f->pass == 0) {             /* nothing usable in view: stir, then plan again */
        float x, y, z; vs_highest(f, &x, &y, &z);
        if (!inside(f, x, y)) { x = 0.5f * (f->tx0 + f->tx1); y = 0.5f * (f->ty0 + f->ty1); }
        if (z < zmin) z = zmin;
        if (z > zmax) z = zmax;
        vr_attempt_t *a = &out->a[out->n++];
        a->tool = VS_FINGERS; a->nudge_first = 1; a->dwell_ms = 500; a->x = x; a->y = y; a->z = z;
        a->yaw = 0; a->open = 0.06f; a->approach_speed = 0.2f; a->press_mm = 0;
    }
    set_note(out, "fingers across the top edge, centred");
    return out->n;
}
