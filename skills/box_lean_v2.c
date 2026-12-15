/* SPDX-License-Identifier: MIT
 * box_lean_v2 - leaning cartons (160 x 100 x 120 mm, 0.60 kg).
 * Field: built-in fingers 0 held in ~35 tries (a 100 mm carton, wider when tilted, plus finger room does not fit
 * a 110 mm jaw); suction held only where a face was near level. A leaning carton turns about one horizontal axis,
 * so its two end faces stay VERTICAL: the wide jaw (tool3, 180 mm) closes along that axis on those faces.
 * Suction goes first only on a near-level, smooth face, cup at the face centre; at most 2 tries per look.
 */
#include "../common/verra_skill.h"
#include <math.h>

static int inside(const vr_frame_t *f, float x, float y)
{ return x >= f->tx0 + 0.02f && x <= f->tx1 - 0.02f && y >= f->ty0 + 0.02f && y <= f->ty1 - 0.02f; }

/* 0 no, 1 possible, 2 good; *sc = score */
static int ok_spot(const vr_frame_t *f, float x, float y, float *sc)
{
    if (!inside(f, x, y)) return 0;
    float z = vs_z(f, x, y);
    if (z < f->zfloor + 0.03f) return 0;
    float s = vs_slope_deg(f, x, y);
    if (s > 30.f) return 0;
    float r = vs_rough_mm(f, x, y);
    if (r > 5.f) return 0;
    float e = vs_edge_dist(f, x, y);
    if (e < 0.019f) return 0;
    int good = s < 15.f && r < 3.f && e >= 0.024f;
    *sc = -s / 8.f - 0.5f * r + 30.f * (e > 0.06f ? 0.06f : e) + 4.f * (z - f->zfloor) - (good ? 0.f : 4.f);
    return 1 + good;
}

static void cup(vr_attempt_t *a, const vr_frame_t *f, float x, float y)
{
    float z = vs_cup_z(f, x, y);
    if (z < f->zfloor) z = f->zfloor;
    if (z > f->zfloor + 0.30f) z = f->zfloor + 0.30f;
    a->tool = VS_SUCTION; a->nudge_first = 0; a->dwell_ms = 400;
    a->x = x; a->y = y; a->z = z; a->yaw = 0; a->open = 0; a->approach_speed = 0.15f; a->press_mm = 8.f;
}

/* wide jaw across the carton at (x,y) along yaw: centred both ways, fingers must fit beside it */
static float jaw(const vr_frame_t *f, float x, float y, float yaw, float maxo, vr_attempt_t *a)
{
    float cx = x, cy = y, ex, ey, w;
    if (vs_width(f, x, y, yaw + 1.5707963f, 0, &cx, &cy) < 0) { cx = x; cy = y; }
    w = vs_width(f, cx, cy, yaw, 0, &ex, &ey);
    if (w < 0.07f || w + 0.03f > maxo || !inside(f, ex, ey)) return -1e9f;
    float open = w + 0.03f, zt = vs_z(f, ex, ey), c = cosf(yaw), s = sinf(yaw), d = open / 2 + VS_F_T / 2;
    float o = open / 2 + VS_F_T + 0.005f;                    /* both fingers inside the tote interior */
    if (!inside(f, ex + c * o, ey + s * o) || !inside(f, ex - c * o, ey - s * o)) return -1e9f;
    if (zt > f->zfloor + 0.32f) return -1e9f;
    float f1 = vs_finger_floor(f, ex + c * d, ey + s * d, yaw), f2 = vs_finger_floor(f, ex - c * d, ey - s * d, yaw);
    float z = zt - 0.06f, zf = (f1 > f2 ? f1 : f2) + 0.004f;
    if (z < zf) z = zf;
    if (z < f->zfloor + 0.01f) z = f->zfloor + 0.01f;
    if (zt - z < 0.025f) return -1e9f;                       /* too little side to hold */
    a->tool = VS_TOOL3; a->nudge_first = 0; a->dwell_ms = 400;
    a->x = ex; a->y = ey; a->z = z; a->yaw = yaw; a->open = open; a->approach_speed = 0.2f; a->press_mm = 0;
    float dep = zt - z > 0.06f ? 0.06f : zt - z;
    return 20.f * dep + 3.f * (zt - f->zfloor) - 4.f * w;
}

static int far_from(const vr_attempt_t *l, int n, float x, float y, float r)
{
    for (int q = 0; q < n; q++) if (hypotf(l[q].x - x, l[q].y - y) < r) return 0;
    return 1;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    vr_attempt_t S[2], J[2]; int ns = 0, nj = 0, sgood = 0;
    float sx = 0, sy = 0, best = -1e8f, best2 = -1e8f, s;
    /* suction: best face spot, moved toward the face centroid (near the centre of mass) */
    for (float x = f->tx0 + 0.02f; x <= f->tx1 - 0.02f; x += 0.02f)
        for (float y = f->ty0 + 0.02f; y <= f->ty1 - 0.02f; y += 0.02f) {
            int g = ok_spot(f, x, y, &s);
            if (g && s > best) { best = s; sx = x; sy = y; sgood = g == 2; }
        }
    if (best > -1e7f) {
        vs_patch_t p; float gx = sx, gy = sy;
        if (vs_patch(f, sx, sy, &p) && p.area_m2 > 0.003f)
            for (int t = 4; t >= 1; t--) {
                float x = sx + (p.cx - sx) * t / 4.f, y = sy + (p.cy - sy) * t / 4.f;
                if (ok_spot(f, x, y, &s) == 2 || (!sgood && ok_spot(f, x, y, &s) && s > best - 1.5f)) { gx = x; gy = y; break; }
            }
        cup(&S[ns++], f, gx, gy);
    }
    /* wide jaw: seeds on items, 6 yaws, keep the best two distinct grasps */
    const vs_tool3_t *t3 = f->tool3;
    if (t3 && t3->family == VS_FAM_FINGERS) {
        float mo = t3->max_open;
        best = best2 = -1e8f;
        for (float x = f->tx0 + 0.03f; x <= f->tx1 - 0.03f; x += 0.04f)
            for (float y = f->ty0 + 0.03f; y <= f->ty1 - 0.03f; y += 0.04f) {
                if (vs_z(f, x, y) < f->zfloor + 0.05f) continue;
                for (int k = 0; k < 6; k++) {
                    vr_attempt_t a; float sc = jaw(f, x, y, k * 0.5235988f, mo, &a);
                    if (sc <= -1e8f) continue;
                    if (nj > 0 && hypotf(J[0].x - a.x, J[0].y - a.y) < 0.05f) {
                        if (sc > best) { J[0] = a; best = sc; }
                    } else if (sc > best) {
                        if (nj > 0) { J[1] = J[0]; best2 = best; nj = 2; } else nj = 1;
                        J[0] = a; best = sc;
                    } else if (sc > best2) { J[1] = a; best2 = sc; if (nj < 2) nj = 2; }
                }
            }
    }
    /* order: a good level face first, then the jaw, then a doubtful face, then built-in suction points */
    out->n = 0;
    if (ns && sgood) out->a[out->n++] = S[0];
    for (int i = 0; i < nj && out->n < 2; i++) out->a[out->n++] = J[i];
    if (ns && !sgood && out->n < 2) out->a[out->n++] = S[0];
    for (int i = 0; i < n && out->n < 2; i++)
        if (c[i].tool == VS_SUCTION && inside(f, c[i].x, c[i].y) && far_from(out->a, out->n, c[i].x, c[i].y, 0.04f))
            cup(&out->a[out->n++], f, c[i].x, c[i].y);
    if (out->n == 0) {
        float x, y, z; vs_highest(f, &x, &y, &z);
        x = fminf(fmaxf(x, f->tx0 + 0.02f), f->tx1 - 0.02f); y = fminf(fmaxf(y, f->ty0 + 0.02f), f->ty1 - 0.02f);
        cup(&out->a[out->n++], f, x, y); out->a[0].nudge_first = f->pass == 0;
    }
    const char *m = "level face: cup at centre; leaning: wide jaw on end faces";
    for (int i = 0; m[i] && i < 63; i++) { out->note[i] = m[i]; out->note[i + 1] = 0; }
    return out->n;
}
