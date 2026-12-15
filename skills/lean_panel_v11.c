/* lean_panel - sheet panels (240x170x9 mm, 1 kg) standing/leaning in the tote.
 * The face of a leaning panel is too steep for the cup, so the reliable grasp is the fingers across the 9 mm
 * top edge. A 1 kg panel twists out of the jaw unless the jaw is at the MIDDLE of that edge (its centre of mass
 * hangs below the edge midpoint), so: trace the top edge (ridge) from each built-in finger seed, grip at the
 * midpoint, jaw perpendicular to the ridge, narrow opening, highest panel first. Then flat-face suction near a
 * patch centroid; if nothing fits, stir first.
 */
#include "../common/verra_skill.h"
#include <math.h>
#include <string.h>

/* highest point within +-r along (ux,uy) of (x,y) */
static float crest(const vr_frame_t *f, float x, float y, float ux, float uy, float r, float *bx, float *by)
{
    float best = -1e9f, st = r > 0.012f ? 0.006f : 0.003f;      /* <= 11 reads per call */
    *bx = x; *by = y;
    for (float s = -r; s <= r + 1e-6f; s += st) {
        float px = x + s * ux, py = y + s * uy, z = vs_z(f, px, py);
        if (z > best) { best = z; *bx = px; *by = py; }
    }
    return best;
}

static int inside(const vr_frame_t *f, float x, float y, float m)
{
    return x > f->tx0 + m && x < f->tx1 - m && y > f->ty0 + m && y < f->ty1 - m;
}

static void put(vr_plan_t *o, int tool, float x, float y, float z, float yaw, float open)
{
    vr_attempt_t *a = &o->a[o->n++];
    memset(a, 0, sizeof *a);
    a->tool = tool; a->x = x; a->y = y; a->z = z; a->yaw = yaw; a->open = open;
    a->dwell_ms = tool == VS_FINGERS ? 400 : 300;
    a->approach_speed = tool == VS_FINGERS ? 0.2f : 0.15f;
    a->press_mm = tool == VS_FINGERS ? 0.f : 5.f;
}

/* plan a finger grasp at the middle of the ridge through seed c; returns score or -1 */
static float edge_grip(const vr_frame_t *f, const vr_cand_t *c, float g[5])
{
    float ux = cosf(c->yaw), uy = sinf(c->yaw), px = c->x, py = c->y;
    float zc = crest(f, c->x, c->y, ux, uy, 0.03f, &px, &py);
    if (zc < f->zfloor + 0.04f) return -1;                       /* lying flat: not a finger job */
    float e[2][2];
    for (int sd = 0; sd < 2; sd++) {
        float dx = (sd ? 1.f : -1.f) * -uy, dy = (sd ? 1.f : -1.f) * ux;
        float qx = px, qy = py, zp = zc;
        for (int k = 0; k < 36; k++) {                           /* 8 mm steps, <= 0.29 m each way */
            float cx = qx, cy = qy, z = crest(f, qx + 0.008f * dx, qy + 0.008f * dy, ux, uy, 0.009f, &cx, &cy);
            if (z < zp - 0.010f || z > zp + 0.015f) break;      /* end of the edge, or something over it */
            qx = cx; qy = cy; zp = z;
        }
        e[sd][0] = qx; e[sd][1] = qy;
    }
    float vx = e[1][0] - e[0][0], vy = e[1][1] - e[0][1], L = hypotf(vx, vy);
    float mx = 0.5f * (e[0][0] + e[1][0]), my = 0.5f * (e[0][1] + e[1][1]), yaw = c->yaw;
    if (L > 0.05f) {
        vx /= L; vy /= L;
        yaw = atan2f(vy, vx) + 1.5707963f;
        if (L > 0.27f) {                                          /* two panels in line: take the seed's one */
            float d0 = hypotf(px - e[0][0], py - e[0][1]), d1 = hypotf(px - e[1][0], py - e[1][1]);
            if (d0 < d1) { mx = e[0][0] + 0.12f * vx; my = e[0][1] + 0.12f * vy; }
            else         { mx = e[1][0] - 0.12f * vx; my = e[1][1] - 0.12f * vy; }
        }
    }
    ux = cosf(yaw); uy = sinf(yaw);
    float zm = crest(f, mx, my, ux, uy, 0.02f, &mx, &my);
    float d0 = zc - c->z; if (d0 < 0.012f) d0 = 0.012f; if (d0 > 0.030f) d0 = 0.030f;
    float depths[2] = { d0, 0.012f };
    for (int t = 0; t < 2; t++) {
        float z = zm - depths[t], wx = mx, wy = my;
        float w = vs_width(f, mx, my, yaw, depths[t] * 0.8f, &wx, &wy);
        if (w <= 0 || w > 0.04f) { wx = mx; wy = my; w = 0.012f; }
        float open = w + 0.040f;
        if (c->open > open && c->open < 0.068f) open = c->open;
        open = fminf(fmaxf(open, 0.045f), 0.070f);
        int ok = inside(f, wx, wy, 0.01f) && z > f->zfloor + 0.005f && z < f->zfloor + 0.29f;
        for (int s = -1; s <= 1 && ok; s += 2) {
            float fx = wx + s * (0.5f * open + 0.006f) * ux, fy = wy + s * (0.5f * open + 0.006f) * uy;
            if (!inside(f, fx, fy, 0.008f) || vs_finger_floor(f, fx, fy, yaw) > z - 0.003f) ok = 0;
        }
        if (!ok) continue;
        g[0] = wx; g[1] = wy; g[2] = z; g[3] = yaw; g[4] = open;
        float s = zm - f->zfloor;
        if (L < 0.08f || L > 0.27f) s -= 0.05f;                   /* edge not traced cleanly */
        if (c->open > 0.072f) s -= 0.03f;                         /* seed straddled something */
        return s + 1.f;
    }
    return -1;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    float sc[VS_MAX_CANDS], gr[VS_MAX_CANDS][5];                  /* gr[i] read only where sc[i] >= 0 */
    out->n = 0; out->note[0] = 0;
    if (n > VS_MAX_CANDS) n = VS_MAX_CANDS;
    for (int i = 0; i < n; i++) sc[i] = -1;
    for (int k = 0; k < 10; k++) {                                /* hard cap: the 10 highest finger seeds */
        int b = -1;
        for (int i = 0; i < n; i++)
            if (c[i].tool == VS_FINGERS && sc[i] == -1 && (b < 0 || c[i].z > c[b].z)) b = i;
        if (b < 0) break;
        float s = edge_grip(f, &c[b], gr[b]);
        sc[b] = s >= 0 ? s : -2;                                  /* -2: visited, no grip */
    }
    for (int k = 0; k < 3; k++) {                                 /* fingers at edge middles, highest first */
        int b = -1;
        for (int i = 0; i < n; i++) {
            if (sc[i] < 0) continue;
            int dup = 0;
            for (int q = 0; q < out->n; q++)
                if (hypotf(out->a[q].x - gr[i][0], out->a[q].y - gr[i][1]) < 0.03f) dup = 1;
            if (dup) { sc[i] = -1; continue; }
            if (b < 0 || sc[i] > sc[b]) b = i;
        }
        if (b < 0) break;
        put(out, VS_FINGERS, gr[b][0], gr[b][1], gr[b][2], gr[b][3], gr[b][4]);
        sc[b] = -1;
    }
    int nf = out->n;
    float ps[8], px[8], py[8]; int np = 0;                        /* hard cap: one vs_patch on <= 8 suction seeds */
    for (int i = 0; i < n && np < 8; i++) {
        if (c[i].tool != VS_SUCTION) continue;
        vs_patch_t p; float x = c[i].x, y = c[i].y, s = -1e9f;
        if (vs_patch(f, x, y, &p) && p.area_m2 >= 0.015f && p.tilt_deg <= 14.f) {
            if (inside(f, p.cx, p.cy, 0.02f) && vs_slope_deg(f, p.cx, p.cy) <= 12.f && vs_rough_mm(f, p.cx, p.cy) <= 2.5f)
                { x = p.cx; y = p.cy; s = 0; }
            else if (vs_slope_deg(f, x, y) <= 12.f && vs_rough_mm(f, x, y) <= 2.5f) s = 0;
            if (s == 0 && inside(f, x, y, 0.02f)) s = p.area_m2 * 10.f + (p.zmean - f->zfloor) - 0.01f * p.tilt_deg;
            else s = -1e9f;
        }
        ps[np] = s; px[np] = x; py[np] = y; np++;
    }
    for (int k = 0; k < 2 && out->n < VS_MAX_ATTEMPTS; k++) {     /* suction: flat face, near its centroid */
        int b = -1;
        for (int i = 0; i < np; i++) {
            if (ps[i] <= -1e8f) continue;
            int dup = 0;
            for (int q = nf; q < out->n; q++) if (hypotf(out->a[q].x - px[i], out->a[q].y - py[i]) < 0.05f) dup = 1;
            if (!dup && (b < 0 || ps[i] > ps[b])) b = i;
        }
        if (b < 0) break;
        float z = fminf(fmaxf(vs_cup_z(f, px[b], py[b]), f->zfloor), f->zfloor + 0.29f);
        put(out, VS_SUCTION, px[b], py[b], z, 0, 0);
        ps[b] = -1e9f;
    }
    if (out->n == 0) {                                            /* nothing safe: stir, or the built-in's best */
        float x, y, z; vs_highest(f, &x, &y, &z);
        if (f->pass == 0 && inside(f, x, y, 0.01f)) {
            if (z > f->zfloor + 0.29f) z = f->zfloor + 0.29f;
            put(out, VS_FINGERS, x, y, z, 0, 0.05f); out->a[0].nudge_first = 1;
        } else {
            for (int i = 0; i < n && out->n < 3; i++)
                if (inside(f, c[i].x, c[i].y, 0.002f) && c[i].z >= f->zfloor && c[i].z <= f->zfloor + 0.3f)
                    put(out, c[i].tool, c[i].x, c[i].y, c[i].z, c[i].yaw, c[i].open);
        }
    }
    strcpy(out->note, nf ? "fingers mid top edge" : "suction flat face / fallback");
    return out->n;
}
