/* polybag_v1 - crumpled polybags. The 18 mm cup only seals on a smooth, near-level patch of film (wrinkles
 * over ~3 mm leak, porous film needs a firm press and some settle time) and only lifts the bag if it sits near
 * the bag's centre of mass and the bag is not pinned under a neighbour. The net rates wrinkled spots ~95%.
 * Plan: scan the tote for smooth, level, high spots; re-rank the best by distance to the centre of their flat
 * patch (the bag's centre) and the patch size; up to 3 spread suction tries (press + dwell), then wide finger
 * grasps across a bunched bag, then (first pass only) a nudge.
 */
#include "../common/verra_skill.h"
#include <math.h>

#define K1 24

typedef struct { float x, y, z, s; } pt_t;

static void put(pt_t *t, int *n, int cap, pt_t p)
{
    int i;
    for (i = 0; i < *n; i++)                                  /* keep the list spread: one per 4 cm */
        if (fabsf(t[i].x - p.x) < 0.04f && fabsf(t[i].y - p.y) < 0.04f) break;
    if (i < *n) {
        if (t[i].s >= p.s) return;
        for (; i < *n - 1; i++) t[i] = t[i + 1];
        (*n)--;
    }
    if (*n < cap) i = (*n)++;
    else { i = cap - 1; if (t[i].s >= p.s) return; }
    while (i > 0 && t[i - 1].s < p.s) { t[i] = t[i - 1]; i--; }
    t[i] = p;
}

static void suck(vr_plan_t *o, const vr_frame_t *f, float x, float y, int nudge)
{
    vr_attempt_t *a = &o->a[o->n++];
    float z = vs_cup_z(f, x, y);
    if (z < f->zfloor) z = f->zfloor;
    if (z > f->zfloor + 0.29f) z = f->zfloor + 0.29f;
    a->tool = VS_SUCTION; a->nudge_first = (uint8_t)nudge; a->dwell_ms = 600;
    a->x = x; a->y = y; a->z = z; a->yaw = 0; a->open = 0;
    a->approach_speed = 0.15f; a->press_mm = 8.0f;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    pt_t t1[K1]; int n1 = 0;
    out->n = 0;
    const float m = 0.03f;
    float x0 = f->tx0 + m, x1 = f->tx1 - m, y0 = f->ty0 + m, y1 = f->ty1 - m;
    if (x1 <= x0 || y1 <= y0) return 0;
    float step = 0.008f;
    while (((x1 - x0) / step + 1) * ((y1 - y0) / step + 1) > 1800.f) step *= 1.2f;
    float ztop = f->zfloor;
    for (float y = y0; y <= y1; y += step)
        for (float x = x0; x <= x1; x += step) { float z = vs_z(f, x, y); if (z > ztop) ztop = z; }
    if (ztop < f->zfloor + 0.008f) return 0;

    /* stage 1: smooth, level, high (also score the net's own suction points the same way) */
    for (int k = -1; k < n && k < VS_MAX_CANDS; k++) {
        int gx = k < 0 ? (int)((x1 - x0) / step) + 1 : 1, gy = k < 0 ? (int)((y1 - y0) / step) + 1 : 1;
        if (k >= 0 && c[k].tool != VS_SUCTION) continue;
        for (int j = 0; j < gy; j++) for (int i = 0; i < gx; i++) {
            float x = k < 0 ? x0 + i * step : c[k].x, y = k < 0 ? y0 + j * step : c[k].y;
            if (x < x0 || x > x1 || y < y0 || y > y1) continue;
            float z = vs_z(f, x, y);
            if (z < f->zfloor + 0.008f) continue;
            float r = vs_rough_mm(f, x, y); if (r > 3.0f) continue;
            float sl = vs_slope_deg(f, x, y); if (sl > 15.f) continue;
            pt_t p = { x, y, z, -0.5f * r - 0.06f * sl - 15.f * (ztop - z) };
            put(t1, &n1, K1, p);
        }
    }

    /* stage 2: near the centre of a big flat patch, well inside its edge */
    for (int i = 0; i < n1; i++) {
        vs_patch_t pa;
        if (!vs_patch(f, t1[i].x, t1[i].y, &pa)) { t1[i].s = -1e9f; continue; }
        float e = vs_edge_dist(f, t1[i].x, t1[i].y);
        float d = hypotf(pa.cx - t1[i].x, pa.cy - t1[i].y);
        float s = t1[i].s - 25.f * d + 20.f * (e < 0.05f ? e : 0.05f) + 60.f * (pa.area_m2 < 0.03f ? pa.area_m2 : 0.03f);
        if (e < VS_CUP_R + 0.004f) s -= 5.f;
        if (pa.area_m2 < 0.004f) s -= 5.f;
        t1[i].s = s;
        /* the patch centre itself, if the cup can seal there */
        if (hypotf(pa.cx - t1[i].x, pa.cy - t1[i].y) > 0.01f && pa.cx > x0 && pa.cx < x1 && pa.cy > y0 && pa.cy < y1) {
            float r = vs_rough_mm(f, pa.cx, pa.cy), sl = vs_slope_deg(f, pa.cx, pa.cy);
            float zc = vs_z(f, pa.cx, pa.cy), ec = vs_edge_dist(f, pa.cx, pa.cy);
            if (r < 2.5f && sl < 12.f && ec > VS_CUP_R + 0.006f && fabsf(zc - pa.zmean) < 0.01f) {
                float sc = -0.5f * r - 0.06f * sl - 15.f * (ztop - zc) + 20.f * (ec < 0.05f ? ec : 0.05f)
                         + 60.f * (pa.area_m2 < 0.03f ? pa.area_m2 : 0.03f) + 0.3f;
                if (sc > t1[i].s) { t1[i].x = pa.cx; t1[i].y = pa.cy; t1[i].z = zc; t1[i].s = sc; }
            }
        }
    }

    /* up to 3 suction tries, spread apart */
    int lim = VS_MAX_ATTEMPTS - (f->pass == 0 ? 1 : 0);      /* keep the last slot for a nudge on pass 0 */
    for (int rd = 0; rd < 2; rd++) {
        int want = rd == 0 ? 3 : lim;
        while (out->n < want && out->n < lim) {
            int b = -1; float bs = -1e8f, bx = 0, by = 0;
            for (int i = 0; i < n1 + n && i < n1 + VS_MAX_CANDS; i++) {   /* own points, then the net's */
                int own = i < n1;
                if (!own && (rd == 0 || c[i - n1].tool != VS_SUCTION)) continue;
                float x = own ? t1[i].x : c[i - n1].x, y = own ? t1[i].y : c[i - n1].y;
                float s = own ? t1[i].s : c[i - n1].score - 100.f;
                if (s < -1e8f + 1 || x < x0 || x > x1 || y < y0 || y > y1) continue;
                int far = 1;
                for (int q = 0; q < out->n; q++)
                    if (hypotf(out->a[q].x - x, out->a[q].y - y) < 0.04f) far = 0;
                if (far && s > bs) { bs = s; b = i; bx = x; by = y; }
            }
            if (b < 0) break;
            suck(out, f, bx, by, 0);
        }
        if (rd == 1) break;
        /* wide finger grasps across a bunched bag (narrow ones pinch a wrinkle) */
        for (int k = 0; k < 2 && out->n < lim; k++) {
            int b = -1; float bs = -1e9f;
            for (int i = 0; i < n && i < VS_MAX_CANDS; i++) {
                if (c[i].tool != VS_FINGERS || c[i].open < 0.075f || c[i].open > 0.109f) continue;
                if (c[i].x < f->tx0 || c[i].x > f->tx1 || c[i].y < f->ty0 || c[i].y > f->ty1) continue;
                if (c[i].z < f->zfloor || c[i].z > f->zfloor + 0.30f) continue;
                float s = c[i].score + 5.f * (c[i].z - f->zfloor);
                for (int q = 0; q < out->n; q++)
                    if (out->a[q].tool == VS_FINGERS && hypotf(out->a[q].x - c[i].x, out->a[q].y - c[i].y) < 0.04f) s -= 10.f;
                if (s > bs) { bs = s; b = i; }
            }
            if (b < 0 || bs < -5.f) break;
            vr_attempt_t *a = &out->a[out->n++];
            a->tool = VS_FINGERS; a->nudge_first = 0; a->dwell_ms = 500;
            a->x = c[b].x; a->y = c[b].y; a->z = c[b].z; a->yaw = c[b].yaw;
            a->open = c[b].open + 0.004f > VS_F_MAXOPEN ? VS_F_MAXOPEN : c[b].open + 0.004f;
            a->approach_speed = 0.25f; a->press_mm = 0;
        }
    }

    if (f->pass == 0 && out->n < VS_MAX_ATTEMPTS) {     /* nothing held: stir, then re-plan on the new frame */
        float x, y, z; vs_highest(f, &x, &y, &z);
        x = x < x0 ? x0 : (x > x1 ? x1 : x);
        y = y < y0 ? y0 : (y > y1 ? y1 : y);
        suck(out, f, x, y, 1);
    }
    for (int i = 0; out->n == 0 && i < n && i < VS_MAX_CANDS; i++)   /* last resort: the net's best point */
        if (c[i].tool == VS_SUCTION && c[i].x > x0 && c[i].x < x1 && c[i].y > y0 && c[i].y < y1) suck(out, f, c[i].x, c[i].y, 0);
    if (out->n == 0) return 0;
    const char *msg = "smooth level patch centre, press+dwell; wide fingers";
    for (int i = 0; msg[i] && i < 63; i++) { out->note[i] = msg[i]; out->note[i + 1] = 0; }
    return out->n;
}
