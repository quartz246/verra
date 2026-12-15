/* shaft_v9 - gear shaft (steel cylinder, 44 mm dia, 250 mm long, 0.95 kg).
 * Field data: suction never held (0 of ~50): the 36 mm cup spans a 44 mm cylinder whose surface sags ~9 mm
 * across it, far above the 3-5 mm a cup tolerates. Only fingers ever held (~50%). Misses come from gripping far
 * from the shaft's middle (0.95 kg twists out) or next to a touching neighbour.
 * So: fingers only, no suction tries and no tool change. For each seed (built-in finger pair or highest point)
 * find the shaft's axis (the narrow direction is across), walk the axis to its two ends and grip at the middle,
 * across the shaft, tips below the widest line; require free room for both fingers. Highest shaft first.
 */
#include "../common/verra_skill.h"
#include <math.h>

#define SH_D 0.044f
#define SH_OPEN 0.072f                              /* jaw opening */
#define REACH (0.5f * SH_OPEN + VS_F_T)             /* outer finger face from grasp centre: 48 mm */

typedef struct { float x, y, z, yaw, s; } g_t;

/* build a centred grasp from a seed point and a guess of the closing direction; 0 if not graspable */
static int make_grasp(const vr_frame_t *f, float x, float y, float yaw, g_t *g)
{
    float cx, cy, best = 1e9f, byaw = yaw;
    /* across = the direction where the shaft is narrowest near the guess (check guess and a few others) */
    for (int k = 0; k < 8; k++) {
        float a = yaw + (float)k * 0.3927f;
        float w = vs_width(f, x, y, a, 0.012f, &cx, &cy);
        if (w > 0.f && w < best) { best = w; byaw = a; }
    }
    if (best > 0.065f || best < 0.020f) return 0;
    float ax = byaw + 1.5707963f;
    float len = vs_width(f, x, y, ax, 0.015f, &cx, &cy);       /* walk the axis to both ends */
    if (len < 0.10f) return 0;
    if (len > 0.32f) { cx = x; cy = y; }                        /* ends unclear (crossing/collinear): stay */
    /* re-centre across at the axis midpoint */
    float w = vs_width(f, cx, cy, byaw, 0.012f, &x, &y);
    if (w < 0.020f || w > 0.065f) return 0;
    float c = cosf(byaw), s = sinf(byaw), d = 0.5f * SH_OPEN + 0.5f * VS_F_T;   /* finger centre: 42 mm */
    /* whole finger footprint inside the tote: outer face at REACH along yaw, half breadth across, + margin */
    float mx = fabsf(c) * REACH + fabsf(s) * 0.5f * VS_F_B + 0.004f;
    float my = fabsf(s) * REACH + fabsf(c) * 0.5f * VS_F_B + 0.004f;
    if (x < f->tx0 + mx || x > f->tx1 - mx || y < f->ty0 + my || y > f->ty1 - my) return 0;
    float top = vs_z(f, x, y);
    if (top < f->zfloor + 0.030f) return 0;
    float ff = fmaxf(vs_finger_floor(f, x + d * c, y + d * s, byaw), vs_finger_floor(f, x - d * c, y - d * s, byaw));
    float z = top - 0.030f;                                     /* tips below the widest line */
    if (z < f->zfloor + 0.004f) z = f->zfloor + 0.004f;
    if (ff > z - 0.003f) { z = top - 0.022f; if (ff > z - 0.003f) return 0; }
    if (z > f->zfloor + 0.29f) return 0;
    g->x = x; g->y = y; g->z = z; g->yaw = byaw;
    g->s = 3.f * (top - f->zfloor) + 2.f * fminf(z - 0.003f - ff, 0.02f)
         - (len > 0.32f ? 0.05f : 0.f) - fabsf(len - 0.25f) * 0.2f;
    return 1;
}

static void put(vr_attempt_t *a, const g_t *g, int nudge)
{
    a->tool = VS_FINGERS; a->nudge_first = (uint8_t)nudge; a->dwell_ms = 500;
    a->x = g->x; a->y = g->y; a->z = g->z; a->yaw = g->yaw; a->open = SH_OPEN;
    a->approach_speed = 0.25f; a->press_mm = 0.f;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    g_t gs[VS_MAX_CANDS + 1];
    int ng = 0;
    if (n > VS_MAX_CANDS) n = VS_MAX_CANDS;
    if (n < 0) n = 0;
    out->n = 0;
    for (int i = 0; i < n; i++) {
        float yaw = c[i].tool == VS_FINGERS ? c[i].yaw : 0.f;
        if (make_grasp(f, c[i].x, c[i].y, yaw, &gs[ng])) ng++;
    }
    float hx, hy, hz;
    vs_highest(f, &hx, &hy, &hz);
    if (make_grasp(f, hx, hy, 0.f, &gs[ng])) ng++;
    /* pick up to 5 distinct shafts, best first */
    int used[VS_MAX_CANDS + 1] = {0};
    for (int k = 0; k < 5; k++) {
        int b = -1; float bs = -1e9f;
        for (int i = 0; i < ng; i++) {
            if (used[i]) continue;
            int dup = 0;
            for (int q = 0; q < out->n; q++)
                if (hypotf(out->a[q].x - gs[i].x, out->a[q].y - gs[i].y) < 0.04f) dup = 1;
            if (dup) { used[i] = 1; continue; }
            if (gs[i].s > bs) { bs = gs[i].s; b = i; }
        }
        if (b < 0) break;
        used[b] = 1;
        put(&out->a[out->n++], &gs[b], 0);
    }
    if (f->pass == 0 && out->n < VS_MAX_ATTEMPTS) {        /* last resort: stir, then re-plan */
        g_t g;
        float e = REACH + 0.004f;                           /* fingers clear of every wall at any yaw */
        float x = fminf(fmaxf(hx, f->tx0 + e), f->tx1 - e);
        float y = fminf(fmaxf(hy, f->ty0 + e), f->ty1 - e);
        g.x = x; g.y = y; g.yaw = 0.f;
        g.z = fminf(fmaxf(hz - 0.030f, f->zfloor + 0.004f), f->zfloor + 0.29f);
        if (out->n > 0) g = (g_t){ out->a[0].x, out->a[0].y, out->a[0].z, out->a[0].yaw, 0.f };
        put(&out->a[out->n++], &g, 1);
    }
    const char *m = "fingers centred across shaft";
    int i = 0;
    for (; m[i] && i < 63; i++) out->note[i] = m[i];
    out->note[i] = 0;
    return out->n;
}
