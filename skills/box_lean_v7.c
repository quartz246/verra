/* box_lean: leaning cartons 160x100x120 mm, 0.6 kg.
 * Field: built-in fingers never held (110 mm jaw cannot go around a 100 mm carton that leans); suction held on
 * level faces and missed on tilted ones. So: suction at the centre of level faces first; for leaning cartons, the
 * wide jaw (tool 3) closes along the lean axis, on the two end faces that stay vertical when a carton leans. */
#include "../common/verra_skill.h"
#include <math.h>

#define MAXK 48

static int inside(const vr_frame_t *f, float x, float y, float m)
{
    return x > f->tx0 + m && x < f->tx1 - m && y > f->ty0 + m && y < f->ty1 - m;
}

static int near_any(const vr_plan_t *o, float x, float y, float d)
{
    for (int q = 0; q < o->n; q++)
        if (hypotf(o->a[q].x - x, o->a[q].y - y) < d) return 1;
    return 0;
}

static vr_attempt_t *add(const vr_frame_t *f, vr_plan_t *o, int tool, float x, float y, float z)
{
    vr_attempt_t *a = &o->a[o->n++];
    a->tool = (uint8_t)tool; a->nudge_first = 0; a->dwell_ms = 300;
    a->x = x; a->y = y;
    a->z = fminf(fmaxf(z, f->zfloor + 0.005f), f->zfloor + 0.29f);
    a->yaw = 0; a->open = 0; a->approach_speed = 0.15f; a->press_mm = tool == VS_SUCTION ? 8.f : 0.f;
    return a;
}

/* wide jaw on a leaning face centred at (cx,cy): close along the lean axis (level direction of the face) */
static int jaw(const vr_frame_t *f, vr_plan_t *o, float cx, float cy, float zc)
{
    const vs_tool3_t *T = f->tool3;
    const float d = 0.015f;
    float gx = vs_z(f, cx + d, cy) - vs_z(f, cx - d, cy), gy = vs_z(f, cx, cy + d) - vs_z(f, cx, cy - d);
    if (hypotf(gx, gy) < 1e-4f) return 0;
    float yaw = atan2f(gy, gx) + 1.5707963f, mx, my;
    float w = vs_width(f, cx, cy, yaw, 0.f, &mx, &my);
    if (w < 0.07f || w > T->max_open - 0.03f) return 0;
    float open = fminf(w + 0.04f, T->max_open), c = cosf(yaw), s = sinf(yaw), h = open * 0.5f + 0.008f;
    if (!inside(f, mx + c * h, my + s * h, 0.0f) || !inside(f, mx - c * h, my - s * h, 0.0f)) return 0;
    float fl = fmaxf(vs_finger_floor(f, mx + c * h, my + s * h, yaw), vs_finger_floor(f, mx - c * h, my - s * h, yaw));
    float zt = fmaxf(zc - 0.06f, fl + 0.004f);           /* tips well down the end faces, above what is beside */
    zt = fmaxf(zt, zc - T->finger_len + 0.02f);
    if (zt > zc - 0.025f) return 0;                       /* not enough end face to hold */
    if (near_any(o, mx, my, 0.03f)) return 0;
    vr_attempt_t *a = add(f, o, VS_TOOL3, mx, my, zt);
    a->yaw = yaw; a->open = open; a->dwell_ms = 400; a->approach_speed = 0.2f;
    return 1;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *cands, int ncand, vr_plan_t *out)
{
    (void)cands; (void)ncand;
    float kx[MAXK], ky[MAXK], ks[MAXK], kt[MAXK];
    int nk = 0;
    const float m = 0.022f;
    int step = (int)(0.015f / f->res);
    if (step < 1) step = 1;
    for (int j = step / 2; j < f->h; j += step)
        for (int i = step / 2; i < f->w; i += step) {
            float x = f->x0 + (i + 0.5f) * f->res, y = f->y0 + (j + 0.5f) * f->res;
            if (!inside(f, x, y, m) || f->z[j * f->w + i] < f->zfloor + 0.04f) continue;
            float t = vs_slope_deg(f, x, y);
            if (t > 55.f || vs_rough_mm(f, x, y) > 4.f) continue;
            float e = vs_edge_dist(f, x, y);
            if (e < 0.020f) continue;
            float s = -1.5f * t + 300.f * fminf(e, 0.05f) + 30.f * (f->z[j * f->w + i] - f->zfloor);
            int w = -1;                                   /* keep the best MAXK */
            if (nk < MAXK) {
                w = nk++;
            } else {
                float lo = 1e9f;
                for (int q = 0; q < nk; q++) {
                    if (ks[q] < lo) { lo = ks[q]; w = q; }
                }
                if (s <= lo) w = -1;
            }
            if (w >= 0) { kx[w] = x; ky[w] = y; ks[w] = s; kt[w] = t; }
        }
    /* faces best first: level -> suction at the face centre; leaning -> wide jaw (if we have it) */
    int jaws = f->tool3 && f->tool3->family == VS_FAM_FINGERS;
    float px[8], py[8];
    int np = 0, calls = 0, nsuc = 0, njaw = 0;
    out->n = 0;
    while (out->n < 4 && calls < 10 && np < 8) {
        int b = -1;
        float bs = -1e8f;
        for (int q = 0; q < nk; q++) {
            if (ks[q] > bs) { bs = ks[q]; b = q; }
        }
        if (b < 0) break;
        ks[b] = -1e9f;
        float x = kx[b], y = ky[b], t = kt[b];
        vs_patch_t P;
        calls++;
        if (!vs_patch(f, x, y, &P) || P.area_m2 < 0.004f) continue;
        int dup = 0;
        for (int q = 0; q < np; q++) {
            if (hypotf(px[q] - P.cx, py[q] - P.cy) < 0.04f) dup = 1;
        }
        if (dup) continue;
        px[np] = P.cx; py[np] = P.cy; np++;
        int one = P.area_m2 < 0.021f && inside(f, P.cx, P.cy, m);   /* one carton face: use its centre */
        if (t <= 15.f && nsuc < 2) {
            if (one && vs_slope_deg(f, P.cx, P.cy) <= 15.f && vs_edge_dist(f, P.cx, P.cy) >= 0.02f) { x = P.cx; y = P.cy; }
            if (near_any(out, x, y, 0.05f)) continue;
            add(f, out, VS_SUCTION, x, y, vs_cup_z(f, x, y));
            nsuc++;
        } else if (t > 12.f && jaws && njaw < 2) {
            float cx = one ? P.cx : x, cy = one ? P.cy : y;
            njaw += jaw(f, out, cx, cy, vs_z(f, cx, cy));
        }
    }
    if (out->n == 0) {                                     /* nothing at all: stir, then plan again */
        float x, y, z;
        vs_highest(f, &x, &y, &z);
        x = fminf(fmaxf(x, f->tx0 + m), f->tx1 - m);
        y = fminf(fmaxf(y, f->ty0 + m), f->ty1 - m);
        add(f, out, VS_SUCTION, x, y, vs_cup_z(f, x, y));
        out->a[0].nudge_first = (uint8_t)(f->pass == 0);
    }
    const char *msg = "suction level faces, wide jaw on leaning";
    for (int i = 0; msg[i] && i < 63; i++) { out->note[i] = msg[i]; out->note[i + 1] = 0; }
    return out->n;
}
