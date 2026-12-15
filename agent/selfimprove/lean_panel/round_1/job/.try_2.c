/* lean_panel_v1 - sheet panel 240x170x9 mm, 1.0 kg, standing leaning in the tote.
 * A leaning panel shows the camera a steep face (suction will not seal) and a narrow top edge. Grip the top
 * edge with the fingers: climb to the ridge, sweep yaw for the narrowest width (= across the 9 mm sheet, the
 * panel normal), slide to the middle of the edge (centre of mass under the jaw), check finger room.
 * Panels lying flat get the cup at the centre of their flat patch. Highest edges first, spread over panels.
 */
#include "verra_skill.h"
#include <math.h>
#include <string.h>

#define PI_F 3.14159265f

static int inside(const vr_frame_t *f, float x, float y)
{
    return x > f->tx0 + 0.004f && x < f->tx1 - 0.004f && y > f->ty0 + 0.004f && y < f->ty1 - 0.004f;
}

/* move uphill to the local top (ridge) */
static void climb(const vr_frame_t *f, float *x, float *y)
{
    for (int it = 0; it < 30; it++) {
        float bz = vs_z(f, *x, *y), bx = *x, by = *y;
        for (int k = 0; k < 8; k++) {
            float a = k * PI_F / 4.f, nx = *x + 0.006f * cosf(a), ny = *y + 0.006f * sinf(a);
            if (!inside(f, nx, ny)) continue;
            float z = vs_z(f, nx, ny);
            if (z > bz + 0.0005f) { bz = z; bx = nx; by = ny; }
        }
        if (bx == *x && by == *y) break;
        *x = bx; *y = by;
    }
}

/* narrowest width across (x,y): returns width, sets yaw and the midpoint */
static float narrow(const vr_frame_t *f, float x, float y, int coarse, float *yaw, float *cx, float *cy)
{
    float bw = 1e9f, a0 = *yaw, st = PI_F / 12.f;
    for (int k = 0; coarse && k < 12; k++) {
        float a = k * st, mx, my, w = vs_width(f, x, y, a, 0.f, &mx, &my);
        if (w > 0.f && w < bw) { bw = w; a0 = a; *cx = mx; *cy = my; }
    }
    for (int r = 0; r < 2; r++) {
        st *= 0.5f;
        for (int s = -1; s <= 1; s += 2) {
            float a = a0 + s * st, mx, my, w = vs_width(f, x, y, a, 0.f, &mx, &my);
            if (w > 0.f && w < bw) { bw = w; a0 = a; *cx = mx; *cy = my; }
        }
    }
    *yaw = a0;
    return bw < 1e8f ? bw : -1.f;
}

static int add(vr_plan_t *out, int tool, float x, float y, float z, float yaw, float open)
{
    for (int q = 0; q < out->n; q++)
        if (hypotf(out->a[q].x - x, out->a[q].y - y) < 0.03f) return 0;
    vr_attempt_t *a = &out->a[out->n++];
    memset(a, 0, sizeof *a);
    a->tool = tool; a->x = x; a->y = y; a->z = z; a->yaw = yaw; a->open = open;
    a->dwell_ms = tool == VS_FINGERS ? 400 : 300;
    a->approach_speed = 0.2f; a->press_mm = tool == VS_SUCTION ? 5.f : 0.f;
    return 1;
}

typedef struct { float s, x, y, z, yaw, open; int tool; } opt_t;

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    opt_t o[VS_MAX_CANDS + 1]; int no = 0;
    float zmax = f->zfloor + 0.29f;
    float rx[10], ry[10]; int nr = 0, npatch = 0;
    out->n = 0;
    for (int i = -1; i < n && i < VS_MAX_CANDS && nr < 10; i++) {
        float x, y, z0;
        if (i < 0) vs_highest(f, &x, &y, &z0); else { x = c[i].x; y = c[i].y; }
        if (!inside(f, x, y)) continue;
        /* flat-lying panel: cup at the patch centre (patch fill is costly: few, flat seeds only) */
        vs_patch_t p;
        if (npatch < 3 && vs_slope_deg(f, x, y) < 10.f && ++npatch &&
            vs_patch(f, x, y, &p) && p.area_m2 > 0.02f && p.tilt_deg < 10.f && inside(f, p.cx, p.cy) &&
            vs_slope_deg(f, p.cx, p.cy) < 10.f && vs_rough_mm(f, p.cx, p.cy) < 2.5f &&
            vs_edge_dist(f, p.cx, p.cy) > 0.025f && no < VS_MAX_CANDS) {
            float cz = vs_cup_z(f, p.cx, p.cy);
            if (cz > f->zfloor && cz < zmax)
                o[no++] = (opt_t){ 0.5f + (cz - f->zfloor), p.cx, p.cy, cz, 0.f, 0.f, VS_SUCTION };
        }
        /* standing/leaning panel: fingers across the top edge, centred along it */
        climb(f, &x, &y);
        int seen = 0;
        for (int q = 0; q < nr; q++) if (hypotf(rx[q] - x, ry[q] - y) < 0.025f) seen = 1;
        if (seen) continue;
        rx[nr] = x; ry[nr] = y; nr++;
        float yaw = 0, cx = x, cy = y;
        float w = narrow(f, x, y, 1, &yaw, &cx, &cy);
        if (w < 0.006f || w > 0.060f) continue;
        float ex, ey, ea = yaw + PI_F / 2.f;
        float len = vs_width(f, cx, cy, ea, 0.015f, &ex, &ey);
        if (len > 0.03f && inside(f, ex, ey) && hypotf(ex - cx, ey - cy) < 0.15f) {
            float y2 = yaw, mx = ex, my = ey;
            climb(f, &mx, &my);
            float w2 = narrow(f, mx, my, 0, &y2, &mx, &my);
            if (w2 > 0.006f && w2 < 0.060f && inside(f, mx, my)) { cx = mx; cy = my; yaw = y2; w = w2; }
        }
        float top = vs_z(f, cx, cy);
        if (top - f->zfloor < 0.03f) continue;               /* not a standing edge */
        float open = w + 0.035f; if (open < 0.045f) open = 0.045f; if (open > VS_F_MAXOPEN) open = VS_F_MAXOPEN;
        float ux = cosf(yaw), uy = sinf(yaw), r = open / 2.f + VS_F_T / 2.f;
        int ok = 0; float z = 0;
        for (int d = 0; d < 3 && !ok; d++) {
            z = top - (0.022f - 0.005f * d);
            if (z < f->zfloor + 0.005f) z = f->zfloor + 0.005f;
            float f1 = vs_finger_floor(f, cx + r * ux, cy + r * uy, yaw);
            float f2 = vs_finger_floor(f, cx - r * ux, cy - r * uy, yaw);
            ok = f1 <= z - 0.003f && f2 <= z - 0.003f;
        }
        if (!ok || z > zmax || no >= VS_MAX_CANDS) continue;
        if (yaw >= PI_F) yaw -= PI_F;
        o[no++] = (opt_t){ 1.0f + (top - f->zfloor) - 2.f * fabsf(w - 0.02f), cx, cy, z, yaw, open, VS_FINGERS };
    }
    /* best first, then fall back on the built-in fingers, then the built-in anything */
    int used[VS_MAX_CANDS + 1] = {0};
    for (int k = 0; k < no && out->n < 4; k++) {
        int b = -1;
        for (int i = 0; i < no; i++) if (!used[i] && (b < 0 || o[i].s > o[b].s)) b = i;
        used[b] = 1;
        add(out, o[b].tool, o[b].x, o[b].y, o[b].z, o[b].yaw, o[b].open);
    }
    if (out->n == 0 && f->pass == 0) {
        float x, y, z; vs_highest(f, &x, &y, &z);
        if (z > zmax) z = zmax;
        add(out, VS_FINGERS, x, y, z, 0.f, 0.05f);
        out->a[0].nudge_first = 1;
    }
    for (int i = 0; i < n && out->n < 3 && out->n == 0; i++) {
        if (!inside(f, c[i].x, c[i].y) || c[i].z < f->zfloor || c[i].z > zmax) continue;
        add(out, c[i].tool, c[i].x, c[i].y, c[i].z, c[i].yaw, c[i].open > VS_F_MAXOPEN ? VS_F_MAXOPEN : c[i].open);
    }
    const char *m = "fingers across the top edge, centred";
    strncpy(out->note, m, 63); out->note[63] = 0;
    return out->n;
}
