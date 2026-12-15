/* box_lean - leaning cartons 160x100x120 mm, 0.60 kg.
 * Field data: the built-in fingers never held (0 of 22): they open at most 110 mm, the carton is 100-160 mm, and
 * across the lean its sides are tilted out of the friction cone. The cup holds on a flat, mildly tilted face near
 * its middle, but a steeply leaning carton has no such face. A carton leaning on the wall or a neighbour turns
 * about a horizontal axis, so its two END faces stay vertical: a wide jaw (tool 3, 180 mm) closing along that
 * axis (the level direction of the tilted top) grips two vertical faces at any lean.
 * Plan: up to 2 cup tries on good flat faces, then up to 2 wide-jaw tries on leaning cartons, then stir.
 */
#include "../common/verra_skill.h"
#include <math.h>
#include <string.h>

#define NB 10
typedef struct { float x, y, s; } pt_t;

static float cup_score(const vr_frame_t *f, float x, float y)
{
    if (vs_cup_z(f, x, y) - f->zfloor < 0.03f) return -1e9f;
    float t = vs_slope_deg(f, x, y);
    if (t > 24.f) return -1e9f;
    float r = vs_rough_mm(f, x, y);
    if (r > 3.5f) return -1e9f;
    float e = vs_edge_dist(f, x, y);
    if (e < 0.016f) return -1e9f;
    return -t / 8.f - r / 1.5f + 30.f * fminf(e, 0.05f);
}

static void keep(pt_t *b, int *nb, float x, float y, float s)
{
    for (int i = 0; i < *nb; i++)
        if (hypotf(b[i].x - x, b[i].y - y) < 0.06f) {
            if (s > b[i].s) { b[i].x = x; b[i].y = y; b[i].s = s; }
            return;
        }
    if (*nb < NB) { b[*nb].x = x; b[*nb].y = y; b[*nb].s = s; (*nb)++; return; }
    int w = 0;
    for (int i = 1; i < NB; i++) if (b[i].s < b[w].s) w = i;
    if (s > b[w].s) { b[w].x = x; b[w].y = y; b[w].s = s; }
}

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    pt_t cu[NB], ti[NB]; int ncu = 0, nti = 0;
    const float m = 0.02f, st = 0.018f;
    const vs_tool3_t *t3 = f->tool3;
    int jaw = t3 && t3->family == VS_FAM_FINGERS;
    memset(out, 0, sizeof(*out));
    for (float y = f->ty0 + m; y <= f->ty1 - m; y += st)
        for (float x = f->tx0 + m; x <= f->tx1 - m; x += st) {
            float h = vs_z(f, x, y) - f->zfloor;
            if (h < 0.04f) continue;
            float s = cup_score(f, x, y);
            if (s > -1e8f) keep(cu, &ncu, x, y, s);
            else if (jaw) {
                float t = vs_slope_deg(f, x, y);
                if (t > 20.f && t < 80.f) keep(ti, &nti, x, y, h);    /* leaning carton, highest first */
            }
        }
    for (int i = 0; i < n && i < VS_MAX_CANDS; i++) {
        if (c[i].tool != VS_SUCTION) continue;
        float s = cup_score(f, c[i].x, c[i].y);
        if (s > -1e8f) keep(cu, &ncu, c[i].x, c[i].y, s);
    }
    for (int i = 0; i < ncu; i++) {                            /* cup to the middle of a single carton face */
        vs_patch_t p;
        if (!vs_patch(f, cu[i].x, cu[i].y, &p)) continue;
        if (p.area_m2 < 0.004f || p.area_m2 > 0.021f) continue;
        if (p.cx < f->tx0 + m || p.cx > f->tx1 - m || p.cy < f->ty0 + m || p.cy > f->ty1 - m) continue;
        float s = cup_score(f, p.cx, p.cy);
        if (s > -1e8f) { cu[i].x = p.cx; cu[i].y = p.cy; cu[i].s = s + 1.f; }
    }
    for (int k = 0; k < 2 && ncu > 0; k++) {
        int w = 0;
        for (int i = 1; i < ncu; i++) if (cu[i].s > cu[w].s) w = i;
        vr_attempt_t *a = &out->a[out->n++];
        a->tool = VS_SUCTION; a->dwell_ms = 300; a->x = cu[w].x; a->y = cu[w].y;
        a->z = clampf(vs_cup_z(f, a->x, a->y), f->zfloor, f->zfloor + 0.30f);
        a->approach_speed = 0.15f; a->press_mm = 6.f;
        cu[w] = cu[--ncu];
    }
    /* wide jaw along the level line of a leaning carton's top: closes on its two vertical end faces */
    int nj = 0;
    while (jaw && nti > 0 && nj < 2 && out->n < VS_MAX_ATTEMPTS - 1) {
        int w = 0;
        for (int i = 1; i < nti; i++) if (ti[i].s > ti[w].s) w = i;
        float x = ti[w].x, y = ti[w].y, d = 0.009f;
        ti[w] = ti[--nti];
        float gx = vs_z(f, x + d, y) - vs_z(f, x - d, y), gy = vs_z(f, x, y + d) - vs_z(f, x, y - d);
        if (hypotf(gx, gy) < 1e-4f) continue;
        float yaw = atan2f(gx, -gy), cx, cy;                   /* perpendicular to the downhill direction */
        float wd = vs_width(f, x, y, yaw, 0.f, &cx, &cy);
        if (wd < 0.08f || wd > t3->max_open - 0.025f) continue;
        if (cx < f->tx0 + m || cx > f->tx1 - m || cy < f->ty0 + m || cy > f->ty1 - m) continue;
        float zt = vs_z(f, cx, cy);
        float z = fmaxf(zt - fminf(0.05f, 0.5f * (zt - f->zfloor)), f->zfloor + 0.01f);
        float open = fminf(wd + 0.025f, t3->max_open);
        float ox = cosf(yaw) * (open * 0.5f + 0.006f), oy = sinf(yaw) * (open * 0.5f + 0.006f);
        if (vs_finger_floor(f, cx + ox, cy + oy, yaw) > z - 0.003f) continue;
        if (vs_finger_floor(f, cx - ox, cy - oy, yaw) > z - 0.003f) continue;
        vr_attempt_t *a = &out->a[out->n++];
        a->tool = VS_TOOL3; a->dwell_ms = 400; a->x = cx; a->y = cy;
        a->z = clampf(z, f->zfloor, f->zfloor + 0.30f);
        a->yaw = yaw; a->open = open; a->approach_speed = 0.2f;
        nj++;
    }
    if (out->n == 0 || (f->pass == 0 && out->n < VS_MAX_ATTEMPTS)) {   /* last resort: stir, then plan again */
        float x, y, z; vs_highest(f, &x, &y, &z);
        vr_attempt_t *a = &out->a[out->n++];
        a->tool = VS_SUCTION; a->nudge_first = f->pass == 0; a->dwell_ms = 300;
        a->x = clampf(x, f->tx0 + m, f->tx1 - m); a->y = clampf(y, f->ty0 + m, f->ty1 - m);
        a->z = clampf(z, f->zfloor, f->zfloor + 0.30f); a->approach_speed = 0.15f; a->press_mm = 6.f;
    }
    strncpy(out->note, "cup on flat face, wide jaw on end faces", 63);
    return out->n;
}
