/* lean_panel - sheet panels 240x170x9 mm, 1.0 kg, leaning in the tote.
 * A leaning panel shows a steep face (suction cannot seal on it, the cup comes straight down) and a 9 mm top
 * edge. Fingers close ACROSS that edge (narrow opening: one panel, not two), at the MIDDLE of the edge so the
 * 1 kg panel does not twist out. A panel lying flat is taken with suction at its centroid instead.
 */
#include "../common/verra_skill.h"
#include <math.h>
#include <string.h>

#define OPEN_MIN 0.030f
#define OPEN_MAX 0.095f

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

static int fingers_fit(const vr_frame_t *f, float x, float y, float yaw, float open, float z)
{
    float ux = cosf(yaw), uy = sinf(yaw), d = 0.5f * open + 0.5f * VS_F_T;
    return vs_finger_floor(f, x + ux * d, y + uy * d, yaw) <= z - 0.003f &&
           vs_finger_floor(f, x - ux * d, y - uy * d, yaw) <= z - 0.003f;
}

static int inside(const vr_frame_t *f, float x, float y)
{
    return x > f->tx0 + 0.01f && x < f->tx1 - 0.01f && y > f->ty0 + 0.01f && y < f->ty1 - 0.01f;
}

static int near_used(const vr_plan_t *out, float x, float y, float r)
{
    for (int q = 0; q < out->n; q++)
        if (hypotf(out->a[q].x - x, out->a[q].y - y) < r) return 1;
    return 0;
}

static void add(const vr_frame_t *f, vr_plan_t *out, int tool, float x, float y, float z, float yaw, float open)
{
    vr_attempt_t *a = &out->a[out->n++];
    memset(a, 0, sizeof *a);
    a->tool = (uint8_t)tool;
    a->x = clampf(x, f->tx0 + 0.005f, f->tx1 - 0.005f);
    a->y = clampf(y, f->ty0 + 0.005f, f->ty1 - 0.005f);
    a->z = clampf(z, f->zfloor + 0.001f, f->zfloor + 0.295f);
    a->yaw = yaw; a->open = clampf(open, 0.f, VS_F_MAXOPEN);
    if (tool == VS_FINGERS) { a->dwell_ms = 400; a->approach_speed = 0.25f; a->press_mm = 0; }
    else { a->dwell_ms = 500; a->approach_speed = 0.15f; a->press_mm = 8.f; }
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    float sx[VS_MAX_CANDS], sy[VS_MAX_CANDS], sz[VS_MAX_CANDS], sc[VS_MAX_CANDS];
    int ok[VS_MAX_CANDS], used[VS_MAX_CANDS];
    if (n > VS_MAX_CANDS) n = VS_MAX_CANDS;
    if (n < 0) n = 0;
    out->n = 0;

    /* 1. flat-lying panel: suction at the centroid of a big level patch */
    vs_patch_t best_p; int have_p = 0, np = 0;
    for (int i = 0; i < n && np < 2; i++) {
        if (c[i].tool != VS_SUCTION || vs_slope_deg(f, c[i].x, c[i].y) > 12.f) continue;
        vs_patch_t p; np++;
        if (!vs_patch(f, c[i].x, c[i].y, &p)) continue;
        if (p.tilt_deg > 12.f || p.area_m2 < 0.022f || p.area_m2 > 0.06f) continue;
        if (!have_p || p.zmean > best_p.zmean) { best_p = p; have_p = 1; }
    }
    if (have_p && inside(f, best_p.cx, best_p.cy) && vs_slope_deg(f, best_p.cx, best_p.cy) < 12.f &&
        vs_rough_mm(f, best_p.cx, best_p.cy) < 3.f && vs_edge_dist(f, best_p.cx, best_p.cy) > VS_CUP_R)
        add(f, out, VS_SUCTION, best_p.cx, best_p.cy, vs_cup_z(f, best_p.cx, best_p.cy), 0, 0);

    /* 2. fingers across the top edge, moved to the middle of the edge */
    for (int i = 0; i < n; i++) {   /* pre-rank the narrow pairs cheaply */
        ok[i] = 0; used[i] = 0;
        if (c[i].tool == VS_FINGERS && c[i].open >= OPEN_MIN && c[i].open <= OPEN_MAX) {
            ok[i] = 1; sc[i] = c[i].score + 2.f * (c[i].z - f->zfloor) - (c[i].open > 0.072f ? 1.f : 0.f);
        }
    }
    for (int k = 0; k < 10; k++) {  /* refine at most 10 of them */
        int i = -1;
        for (int j = 0; j < n; j++) if (ok[j] == 1 && (i < 0 || sc[j] > sc[i])) i = j;
        if (i < 0) break;
        ok[i] = 2;
        float ex = 0, ey = 0, depth = vs_z(f, c[i].x, c[i].y) - c[i].z;
        float len = vs_width(f, c[i].x, c[i].y, c[i].yaw + 1.5707963f, 0.015f, &ex, &ey);
        sx[i] = c[i].x; sy[i] = c[i].y; sz[i] = c[i].z;
        float off = 0.f;
        if (len > 0.10f && len < 0.28f && inside(f, ex, ey)) {
            float nz = vs_z(f, ex, ey) - depth;
            if (fingers_fit(f, ex, ey, c[i].yaw, c[i].open, nz)) { sx[i] = ex; sy[i] = ey; sz[i] = nz; }
            else off = hypotf(ex - c[i].x, ey - c[i].y);
        } else off = 0.05f;
        sc[i] = c[i].score + 2.f * (sz[i] - f->zfloor) - 6.f * off - 3.f * fabsf(c[i].open - 0.058f)
              - (c[i].open > 0.072f ? 1.f : 0.f);
    }
    for (int got = 0; got < (f->pass == 0 ? 3 : 4) && out->n < 4; got++) {
        int b = -1;
        for (int i = 0; i < n; i++)
            if (ok[i] == 2 && !used[i] && !near_used(out, sx[i], sy[i], 0.03f) && (b < 0 || sc[i] > sc[b])) b = i;
        if (b < 0) break;
        used[b] = 1;
        add(f, out, VS_FINGERS, sx[b], sy[b], sz[b], c[b].yaw, c[b].open);
    }
    if (out->n > 0) {               /* last resort: the chooser's best suction spot (holds on flat panels) */
        int b = -1;
        for (int i = 0; i < n; i++)
            if (c[i].tool == VS_SUCTION && !near_used(out, c[i].x, c[i].y, 0.03f) && (b < 0 || c[i].score > c[b].score)) b = i;
        if (b >= 0) add(f, out, VS_SUCTION, c[b].x, c[b].y, c[b].z, 0, 0);
        if (f->pass == 0 && out->n < VS_MAX_ATTEMPTS) {   /* still nothing: stir, re-plan on a new frame */
            out->a[out->n] = out->a[0];
            out->a[out->n++].nudge_first = 1;
        }
    }

    /* 3. nothing narrow enough: nudge (first pass) or fall back to the chooser's own best */
    if (out->n == 0) {
        int b = -1;
        for (int i = 0; i < n; i++) if (b < 0 || c[i].score > c[b].score) b = i;
        if (f->pass == 0) {
            float x, y, z;
            vs_highest(f, &x, &y, &z);
            if (!inside(f, x, y)) { x = 0.5f * (f->tx0 + f->tx1); y = 0.5f * (f->ty0 + f->ty1); }
            add(f, out, VS_FINGERS, x, y, z - 0.02f, 0, 0.06f);
            out->a[0].nudge_first = 1;
        }
        if (b >= 0 && out->n < VS_MAX_ATTEMPTS)
            add(f, out, c[b].tool, c[b].x, c[b].y, c[b].z, c[b].yaw, c[b].open);
    }
    const char *m = have_p ? "flat: cup at centroid; fingers mid-edge" : "fingers across top edge, mid-edge";
    strncpy(out->note, m, 63); out->note[63] = 0;
    return out->n;
}
