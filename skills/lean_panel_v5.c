/* lean_panel_v1 - sheet panels 240x170x9 mm, 1.0 kg, leaning ~45-70 deg against the wall / each other.
 * Suction fails: the faces lean far past the cup's tilt limit; the 9 mm top edge is too narrow for an 18 mm cup.
 * Fingers across the top edge hold, but only near the MIDDLE of the edge (1 kg twists out of an off-centre jaw).
 * So: find a top edge, track the ridge to both ends, grip across the thickness at its midpoint.
 * Fallback: suction at the centroid of a panel lying flat; if nothing at all, nudge.
 */
#include "../common/verra_skill.h"
#include <math.h>

typedef struct { float x, y, z, yaw, open, score; int tool; } G;

static int inside(const vr_frame_t *f, float x, float y, float m)
{ return x > f->tx0 + m && x < f->tx1 - m && y > f->ty0 + m && y < f->ty1 - m; }

/* highest point within +-r of (x,y) along (ux,uy) */
static float ridge(const vr_frame_t *f, float x, float y, float ux, float uy, float r, float *ox, float *oy)
{
    float bz = -1e9f; *ox = x; *oy = y;
    for (float s = -r; s <= r + 1e-4f; s += 0.0015f) {
        float px = x + s * ux, py = y + s * uy, z = vs_z(f, px, py);
        if (z > bz) { bz = z; *ox = px; *oy = py; }
    }
    return bz;
}

/* track the ridge from (x,y) along +-e; returns length, midpoint in *mx,*my */
static float track(const vr_frame_t *f, float x, float y, float ex, float ey, float *mx, float *my)
{
    float end[2][2];
    for (int sd = 0; sd < 2; sd++) {
        float px = x, py = y, pz = vs_z(f, x, y), z0 = pz, dx = sd ? -ex : ex, dy = sd ? -ey : ey;
        for (int k = 0; k < 110; k++) {
            float qx, qy, qz = ridge(f, px + 0.003f * dx, py + 0.003f * dy, -dy, dx, 0.0045f, &qx, &qy);
            if (qz < pz - 0.010f || qz < z0 - 0.06f || !inside(f, qx, qy, 0.0f)) break;
            px = qx; py = qy; pz = qz;
        }
        end[sd][0] = px; end[sd][1] = py;
    }
    *mx = 0.5f * (end[0][0] + end[1][0]); *my = 0.5f * (end[0][1] + end[1][1]);
    return hypotf(end[0][0] - end[1][0], end[0][1] - end[1][1]);
}

/* finger grasp across the top edge seen at seed (x,y); returns 1 and fills g */
static int edge_grasp(const vr_frame_t *f, float x, float y, G *g)
{
    float rx = x, ry = y, cx, cy, bw = -1, be = 0;
    if (vs_z(f, x, y) < f->zfloor + 0.04f) return 0;
    for (int k = 0; k < 16; k++) {                       /* edge direction = longest walk at the top */
        float e = k * 0.19634954f, w = vs_width(f, rx, ry, e, 0.015f, &cx, &cy);
        if (w > bw) { bw = w; be = e; }
    }
    float ex = cosf(be), ey = sinf(be), mx, my;
    float L = track(f, rx, ry, ex, ey, &mx, &my);
    if (L < 0.08f || L > 0.30f) return 0;
    float ux = -ey, uy = ex;
    float zt = ridge(f, mx, my, ux, uy, 0.009f, &mx, &my);
    if (vs_z(f, mx - 0.015f * ux, my - 0.015f * uy) > vs_z(f, mx + 0.015f * ux, my + 0.015f * uy)) { ux = -ux; uy = -uy; }
    static const float D[3] = {0.025f, 0.018f, 0.032f}, O[3] = {0.004f, 0.0f, 0.008f}, W[3] = {0.060f, 0.075f, 0.090f};
    for (int iw = 0; iw < 3; iw++) for (int id = 0; id < 3; id++) for (int io = 0; io < 3; io++) {
        float z = zt - D[id], gx = mx + O[io] * ux, gy = my + O[io] * uy, h = 0.5f * W[iw] + 0.5f * VS_F_T;
        float yaw = atan2f(uy, ux);
        if (z < f->zfloor + 0.006f || !inside(f, gx, gy, 0.004f)) continue;
        if (!inside(f, gx + h * ux, gy + h * uy, 0.f) || !inside(f, gx - h * ux, gy - h * uy, 0.f)) continue; /* no finger in the wall */
        if (vs_finger_floor(f, gx + h * ux, gy + h * uy, yaw) > z - 0.003f) continue;
        if (vs_finger_floor(f, gx - h * ux, gy - h * uy, yaw) > z - 0.003f) continue;
        g->tool = VS_FINGERS; g->x = gx; g->y = gy; g->z = z; g->yaw = yaw; g->open = W[iw];
        g->score = zt + ((L > 0.15f && L < 0.26f) ? 0.05f : 0.f) - 0.01f * iw;
        return 1;
    }
    return 0;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    G g[24]; int ng = 0, used[VS_MAX_CANDS] = {0};
    float sx[12], sy[12], hz; int ns = 1;
    vs_highest(f, &sx[0], &sy[0], &hz);
    for (; ns < 12; ns++) {                              /* seeds: the highest point + highest candidates */
        int b = -1;
        for (int i = 0; i < n && i < VS_MAX_CANDS; i++) if (!used[i] && (b < 0 || c[i].z > c[b].z)) b = i;
        if (b < 0) break;
        used[b] = 1; sx[ns] = c[b].x; sy[ns] = c[b].y;
    }
    for (int s = 0; s < ns && ng < 24; s++) {
        float x = sx[s], y = sy[s], z = vs_z(f, x, y);
        for (int k = 0; k < 60; k++) {                   /* climb to the top of this edge */
            float bx = x, by = y, bz = z;
            for (int d = 0; d < 8; d++) {
                float px = x + 0.003f * cosf(d * 0.785398f), py = y + 0.003f * sinf(d * 0.785398f), pz = vs_z(f, px, py);
                if (pz > bz + 0.0005f && inside(f, px, py, 0.f)) { bx = px; by = py; bz = pz; }
            }
            if (bz <= z) break;
            x = bx; y = by; z = bz;
        }
        G t; int dup = 0;
        if (!edge_grasp(f, x, y, &t)) continue;
        for (int q = 0; q < ng; q++) if (g[q].tool == VS_FINGERS && hypotf(g[q].x - t.x, g[q].y - t.y) < 0.05f) dup = 1;
        if (!dup) g[ng++] = t;
    }
    float px4[4], py4[4]; int np = 0;                    /* vs_patch is a surface fill: at most 4, never on floor */
    for (int i = 0; i < n && i < VS_MAX_CANDS && ng < 24 && np < 4; i++) {   /* suction only on a panel lying flat */
        if (c[i].tool != VS_SUCTION || !inside(f, c[i].x, c[i].y, 0.018f)) continue;
        if (vs_z(f, c[i].x, c[i].y) < f->zfloor + 0.005f || vs_slope_deg(f, c[i].x, c[i].y) > 12.f) continue;
        int seen = 0;
        for (int q = 0; q < np; q++) if (hypotf(px4[q] - c[i].x, py4[q] - c[i].y) < 0.04f) seen = 1;
        if (seen) continue;
        px4[np] = c[i].x; py4[np] = c[i].y; np++;
        vs_patch_t p;
        if (!vs_patch(f, c[i].x, c[i].y, &p) || p.area_m2 < 0.02f || p.tilt_deg > 12.f) continue;
        float x = c[i].x, y = c[i].y;
        if (inside(f, p.cx, p.cy, 0.02f) && vs_slope_deg(f, p.cx, p.cy) < 12.f && vs_rough_mm(f, p.cx, p.cy) < 3.f
            && vs_edge_dist(f, p.cx, p.cy) > 0.02f) { x = p.cx; y = p.cy; }
        int dup = 0;
        for (int q = 0; q < ng; q++) if (g[q].tool == VS_SUCTION && hypotf(g[q].x - x, g[q].y - y) < 0.05f) dup = 1;
        if (dup) continue;
        G t = {x, y, vs_cup_z(f, x, y), 0, 0, (p.area_m2 > 0.033f && p.tilt_deg < 8.f) ? p.zmean + 0.02f : -1.f + p.area_m2, VS_SUCTION};
        g[ng++] = t;
    }
    out->n = 0;
    for (int k = 0; k < VS_MAX_ATTEMPTS; k++) {
        int b = -1;
        for (int i = 0; i < ng; i++) if (g[i].score > -1e8f && (b < 0 || g[i].score > g[b].score)) b = i;
        if (b < 0) break;
        vr_attempt_t *a = &out->a[out->n++];
        a->tool = (uint8_t)g[b].tool; a->nudge_first = 0;
        a->x = g[b].x; a->y = g[b].y; a->z = g[b].z; a->yaw = g[b].yaw; a->open = g[b].open;
        if (a->z < f->zfloor) a->z = f->zfloor;
        if (a->z > f->zfloor + 0.29f) a->z = f->zfloor + 0.29f;
        a->approach_speed = g[b].tool == VS_FINGERS ? 0.3f : 0.2f;
        a->dwell_ms = g[b].tool == VS_FINGERS ? 400 : 600;
        a->press_mm = g[b].tool == VS_FINGERS ? 0.f : 6.f;
        g[b].score = -1e9f;
    }
    if (out->n == 0 && f->pass)                          /* after a stir with nothing found: built-in's own picks */
        for (int q = 0; q < n && q < VS_MAX_CANDS && out->n < 3; q++) {
            if (c[q].tool > VS_FINGERS || !inside(f, c[q].x, c[q].y, 0.005f) || !(c[q].z == c[q].z)) continue;
            vr_attempt_t *a = &out->a[out->n++];
            a->tool = c[q].tool; a->nudge_first = 0; a->x = c[q].x; a->y = c[q].y;
            a->z = fminf(fmaxf(c[q].z, f->zfloor), f->zfloor + 0.29f);
            a->yaw = c[q].yaw == c[q].yaw ? c[q].yaw : 0.f;
            a->open = c[q].open == c[q].open ? fminf(fmaxf(c[q].open, 0.f), VS_F_MAXOPEN) : 0.06f;
            a->approach_speed = 0.3f; a->dwell_ms = 500; a->press_mm = c[q].tool ? 0.f : 6.f;
        }
    if (out->n == 0 && f->pass == 0) {                   /* nothing grippable: stir, then plan again */
        vr_attempt_t *a = &out->a[out->n++];
        float x = sx[0], y = sy[0];
        if (!inside(f, x, y, 0.01f)) { x = 0.5f * (f->tx0 + f->tx1); y = 0.5f * (f->ty0 + f->ty1); }
        a->tool = VS_FINGERS; a->nudge_first = 1; a->dwell_ms = 400; a->x = x; a->y = y;
        a->z = fminf(fmaxf(vs_z(f, x, y) - 0.02f, f->zfloor + 0.005f), f->zfloor + 0.29f);
        a->yaw = 0; a->open = 0.06f; a->approach_speed = 0.3f; a->press_mm = 0;
    }
    const char *m = "fingers mid top edge; suction if flat";
    for (int i = 0; m[i] && i < 63; i++) { out->note[i] = m[i]; out->note[i + 1] = 0; }
    return out->n;
}
