/* box_lean_v3 - leaning cartons 160x100x120 mm, 0.60 kg.
 * Field: the built-in fingers never held (their 110 mm jaw cannot get around a carton, 100 mm at its narrowest);
 * the cup holds a carton lying flat but not a steep, leaning one. A leaning carton keeps two sides VERTICAL: the
 * ones parallel to its tilt axis. Our wide long jaw (tool3) closes along that axis, across those two sides,
 * centred on the tilted face. Flat faces: cup at the face centre. One try per fresh frame is worth more than
 * stale ones (a failed try moves the cartons): few tries, then stir and plan again. */
#include "../common/verra_skill.h"
#include <math.h>

#define NB 8
typedef struct { float x, y, z, s, tilt; } spot_t;

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

static void consider(spot_t *b, int *nb, spot_t c)
{
    int worst = 0;
    for (int k = 0; k < *nb; k++) {                       /* same face: keep the better one */
        if (hypotf(b[k].x - c.x, b[k].y - c.y) < 0.07f && fabsf(b[k].z - c.z) < 0.03f) {
            if (c.s > b[k].s) b[k] = c;
            return;
        }
        if (b[k].s < b[worst].s) worst = k;
    }
    if (*nb < NB) { b[(*nb)++] = c; return; }
    if (c.s > b[worst].s) b[worst] = c;
}

static float spot_score(const vr_frame_t *f, float x, float y, float t0, float t1, float edmin, float *tz, float *tt)
{
    float z = vs_z(f, x, y);
    if (z < f->zfloor + 0.03f) return -1e9f;
    float t = vs_slope_deg(f, x, y);
    if (t < t0 || t > t1) return -1e9f;
    float r = vs_rough_mm(f, x, y);
    if (r > 3.0f) return -1e9f;
    float ed = vs_edge_dist(f, x, y);
    if (ed < edmin) return -1e9f;
    *tz = z; *tt = t;
    return 8.f * ed - 0.02f * t - 0.1f * r + 1.5f * (z - f->zfloor);
}

/* best spot per face in the tilt band [t0,t1], moved to the face centre (centre of mass side) if still good */
static int scan(const vr_frame_t *f, float t0, float t1, float edmin, spot_t *b)
{
    int nb = 0;
    float m = 0.022f;
    for (int j = 2; j < f->h - 2; j += 3)
        for (int i = 2; i < f->w - 2; i += 3) {
            float x = f->x0 + (i + 0.5f) * f->res, y = f->y0 + (j + 0.5f) * f->res;
            if (x < f->tx0 + m || x > f->tx1 - m || y < f->ty0 + m || y > f->ty1 - m) continue;
            spot_t c; c.x = x; c.y = y;
            c.s = spot_score(f, x, y, t0, t1, edmin, &c.z, &c.tilt);
            if (c.s > -1e8f) consider(b, &nb, c);
        }
    for (int k = 0; k < nb; k++) {
        vs_patch_t p; float z, t;
        if (!vs_patch(f, b[k].x, b[k].y, &p)) continue;
        float s = spot_score(f, p.cx, p.cy, t0, t1, edmin, &z, &t);
        if (s > -1e8f && p.cx > f->tx0 + m && p.cx < f->tx1 - m && p.cy > f->ty0 + m && p.cy < f->ty1 - m) {
            b[k].x = p.cx; b[k].y = p.cy; b[k].z = z; b[k].tilt = t; b[k].s = s;
        }
        b[k].s += 25.f * (p.area_m2 < 0.02f ? p.area_m2 : 0.02f);   /* a whole face in view, not a sliver */
    }
    for (int k = 0; k < nb; k++)                          /* sort best first */
        for (int q = k + 1; q < nb; q++)
            if (b[q].s > b[k].s) { spot_t t = b[k]; b[k] = b[q]; b[q] = t; }
    return nb;
}

static void add_cup(const vr_frame_t *f, vr_plan_t *out, float x, float y, int nudge)
{
    vr_attempt_t *a = &out->a[out->n++];
    a->tool = VS_SUCTION; a->nudge_first = (uint8_t)nudge; a->dwell_ms = 350;
    a->x = clampf(x, f->tx0 + 0.004f, f->tx1 - 0.004f); a->y = clampf(y, f->ty0 + 0.004f, f->ty1 - 0.004f);
    a->z = clampf(vs_cup_z(f, a->x, a->y), f->zfloor, f->zfloor + 0.30f);
    a->yaw = 0; a->open = 0; a->approach_speed = 0.15f; a->press_mm = 6.f;
}

/* jaw along the tilt axis of a leaning carton face at (x,y): returns 1 and fills *a if both fingers fit */
static int jaw(const vr_frame_t *f, float x, float y, vr_attempt_t *a)
{
    const float d = 0.012f, maxo = f->tool3->max_open;
    float gx = (vs_z(f, x + d, y) - vs_z(f, x - d, y)) / (2 * d), gy = (vs_z(f, x, y + d) - vs_z(f, x, y - d)) / (2 * d);
    if (hypotf(gx, gy) < 0.15f) return 0;
    float yaw = atan2f(gy, gx) + 1.5707963f, cx, cy;      /* level direction across the face = tilt axis */
    float w = vs_width(f, x, y, yaw, 0, &cx, &cy);
    if (w < 0.07f || w + 0.03f > maxo) return 0;
    float open = w + 0.03f, h = 0.5f * open + 0.5f * VS_F_T, c = cosf(yaw), s = sinf(yaw);
    float px = cx + h * c, py = cy + h * s, qx = cx - h * c, qy = cy - h * s, m = 0.008f;
    if (px < f->tx0 + m || px > f->tx1 - m || qx < f->tx0 + m || qx > f->tx1 - m) return 0;
    if (py < f->ty0 + m || py > f->ty1 - m || qy < f->ty0 + m || qy > f->ty1 - m) return 0;
    float ztop = vs_z(f, cx, cy), z = ztop - 0.035f;
    float ff = fmaxf(vs_finger_floor(f, px, py, yaw), vs_finger_floor(f, qx, qy, yaw));
    if (ff > z - 0.003f) z = ff + 0.004f;
    if (ztop - z < 0.015f) return 0;                      /* not enough side to hold */
    z = clampf(z, f->zfloor + 0.005f, f->zfloor + 0.30f);
    a->tool = VS_TOOL3; a->nudge_first = 0; a->dwell_ms = 400;
    a->x = clampf(cx, f->tx0 + 0.004f, f->tx1 - 0.004f); a->y = clampf(cy, f->ty0 + 0.004f, f->ty1 - 0.004f);
    a->z = z; a->yaw = yaw; a->open = open; a->approach_speed = 0.2f; a->press_mm = 0;
    return 1;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *cands, int ncand, vr_plan_t *out)
{
    spot_t s[NB], g[NB];
    vr_attempt_t ja[NB];
    out->n = 0;
    int ns = scan(f, 0.f, 12.f, VS_CUP_R + 0.004f, s), nj = 0;
    if (f->tool3 && f->tool3->family == VS_FAM_FINGERS) {
        int ng = scan(f, 12.f, 75.f, 0.012f, g);
        for (int k = 0; k < ng; k++) if (jaw(f, g[k].x, g[k].y, &ja[nj])) nj++;
    }
    int lim = f->pass == 0 ? 3 : 4, is = 0, ij = 0;
    if (ns > 0 && s[0].tilt <= 8.f) add_cup(f, out, s[is].x, s[is].y, 0), is++;   /* carton lying flat: cup */
    while (out->n < lim && (ij < nj || is < ns)) {
        if (ij < nj) out->a[out->n++] = ja[ij++];
        if (out->n < lim && is < ns) add_cup(f, out, s[is].x, s[is].y, 0), is++;
    }
    if (out->n == 0)                                      /* else the chooser's flattest suction spot */
        for (int i = 0; i < ncand && out->n < 1; i++)
            if (cands[i].tool == VS_SUCTION && vs_slope_deg(f, cands[i].x, cands[i].y) < 22.f)
                add_cup(f, out, cands[i].x, cands[i].y, 0);
    if (f->pass == 0 || out->n == 0) {                    /* then stir and plan again on the new frame */
        float x, y, z; vs_highest(f, &x, &y, &z);
        add_cup(f, out, x, y, f->pass == 0);
    }
    const char *msg = "cup on flat cartons, wide jaw on leaning ones";
    int i = 0;
    for (; msg[i] && i < 63; i++) out->note[i] = msg[i];
    out->note[i] = 0;
    return out->n;
}
