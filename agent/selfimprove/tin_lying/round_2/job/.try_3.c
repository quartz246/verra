/* tin_lying_v1 - paint tin (d 110 mm, l 160 mm, 1.6 kg) lying on its side.
 * Fingers cannot open past 110 mm, so suction only. A 55 mm radius bends ~3 mm under an 18 mm cup: the cup seals
 * only exactly on the top ridge (zero tilt), and the heavy tin peels unless the cup is at mid-length.
 * For each seed: find the narrowest width direction (across the axis) -> its midpoint is on the ridge; walk along
 * the axis -> its midpoint is the middle of the tin; re-centre across. Highest, cleanest tins first.
 */
#include "verra_skill.h"
#include <math.h>
#include <string.h>

#define PI_F 3.14159265f

/* yaw of the narrowest width at (x,y), and that width; -1 if none */
static float narrow(const vr_frame_t *f, float x, float y, float *yaw, float *cx, float *cy)
{
    float bw = 1e9f;
    for (int k = 0; k < 24; k++) {
        float t = k * PI_F / 24.f, mx, my;
        float w = vs_width(f, x, y, t, 0.025f, &mx, &my);
        if (w > 0 && w < bw) { bw = w; *yaw = t; *cx = mx; *cy = my; }
    }
    return bw < 1e8f ? bw : -1.f;
}

/* locate the cup point on the tin under (x,y). Returns a quality score (<0: reject). */
static float locate(const vr_frame_t *f, float x, float y, float *ox, float *oy)
{
    float yaw = 0, cx, cy;
    float wa = narrow(f, x, y, &yaw, &cx, &cy);
    if (wa < 0.05f || wa > 0.13f) return -1.f;               /* not one tin across */
    float ay = yaw + PI_F / 2, lx, ly;                         /* axis direction */
    float wl = vs_width(f, cx, cy, ay, 0.025f, &lx, &ly);
    if (wl < 0) return -1.f;
    if (wl > 0.21f) {                                          /* end to end: pick the half holding the seed */
        float ux = cosf(ay), uy = sinf(ay);
        float s = (cx - lx) * ux + (cy - ly) * uy;
        float sg = s >= 0 ? 1.f : -1.f;
        float e = wl * 0.5f - 0.08f;                           /* far end of the seed's tin */
        lx += sg * e * ux; ly += sg * e * uy;
        wl = 0.16f;
    }
    /* re-centre across the axis at mid-length */
    float w2 = vs_width(f, lx, ly, yaw, 0.025f, &cx, &cy);
    if (w2 < 0.05f || w2 > 0.13f) { cx = lx; cy = ly; }
    /* fine ridge search across the axis: highest point within +-9 mm */
    float ux = cosf(yaw), uy = sinf(yaw), bz = -1e9f, bx = cx, by = cy;
    for (int k = -6; k <= 6; k++) {
        float px = cx + k * 0.0015f * ux, py = cy + k * 0.0015f * uy;
        float z = vs_z(f, px, py) - 0.5f * (vs_rough_mm(f, px, py) * 0.001f);
        if (z > bz) { bz = z; bx = px; by = py; }
    }
    *ox = bx; *oy = by;
    float sl = vs_slope_deg(f, bx, by), ro = vs_rough_mm(f, bx, by);
    if (sl > 20.f || ro > 6.f) return -1.f;
    float q = 10.f * (vs_z(f, bx, by) - f->zfloor) - 0.05f * sl - 0.1f * ro;
    q -= 3.f * fabsf(wl - 0.16f) + 3.f * fabsf(wa - 0.10f);
    /* ridge covered by another tin near the ends? */
    float zt = vs_z(f, bx, by);
    float ax = cosf(ay), axy = sinf(ay);
    for (int s = -1; s <= 1; s += 2)
        if (vs_z(f, bx + s * 0.06f * ax, by + s * 0.06f * axy) > zt + 0.01f) q -= 1.f;
    return q;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    float sx[24], sy[24], px[24], py[24], q[24];
    int ns = 0, np = 0;
    memset(out, 0, sizeof(*out));
    /* seeds from the height map (the candidates' x,y are not in the cell frame): highest grid points, spaced */
    (void)c; (void)n;
    float hx, hy, hz; vs_highest(f, &hx, &hy, &hz);
    sx[ns] = hx; sy[ns] = hy; ns++;
    while (ns < 16) {
        float bz = f->zfloor + 0.04f, bx = 0, by = 0; int got = 0;
        for (int j = 2; j < f->h - 2; j += 5)
            for (int i = 2; i < f->w - 2; i += 5) {
                float z = f->z[j * f->w + i];
                if (!(z > bz)) continue;
                float x = f->x0 + (i + 0.5f) * f->res, y = f->y0 + (j + 0.5f) * f->res;
                if (x < f->tx0 + 0.01f || x > f->tx1 - 0.01f || y < f->ty0 + 0.01f || y > f->ty1 - 0.01f) continue;
                int near = 0;
                for (int k = 0; k < ns && !near; k++) if (hypotf(sx[k] - x, sy[k] - y) < 0.045f) near = 1;
                if (near) continue;
                bz = z; bx = x; by = y; got = 1;
            }
        if (!got) break;
        sx[ns] = bx; sy[ns] = by; ns++;
    }
    for (int s = 0; s < ns; s++) {
        float x, y, qq = locate(f, sx[s], sy[s], &x, &y);
        if (qq < -0.5f) continue;
        int dup = -1;
        for (int k = 0; k < np; k++) if (hypotf(px[k] - x, py[k] - y) < 0.04f) dup = k;
        if (dup >= 0) { if (qq > q[dup]) { px[dup] = x; py[dup] = y; q[dup] = qq; } continue; }
        if (np < 24) { px[np] = x; py[np] = y; q[np] = qq; np++; }
    }
    float m = 0.003f;
    while (out->n < 4 && np > 0) {
        int b = 0;
        for (int k = 1; k < np; k++) if (q[k] > q[b]) b = k;
        float x = px[b], y = py[b];
        px[b] = px[np - 1]; py[b] = py[np - 1]; q[b] = q[np - 1]; np--;
        if (x < f->tx0 + m || x > f->tx1 - m || y < f->ty0 + m || y > f->ty1 - m) continue;
        float z = vs_cup_z(f, x, y);
        if (z < f->zfloor || z > f->zfloor + 0.29f) continue;
        vr_attempt_t *a = &out->a[out->n++];
        a->tool = VS_SUCTION; a->dwell_ms = 700; a->x = x; a->y = y; a->z = z;
        a->approach_speed = 0.12f; a->press_mm = 8.f;
    }
    /* nothing located: flattest of the highest seeds, so the line is still answered (in range) */
    for (int s = 0; s < ns && out->n < 2; s++) {
        float x = sx[s], y = sy[s];
        if (x < f->tx0 + m || x > f->tx1 - m || y < f->ty0 + m || y > f->ty1 - m) continue;
        if (out->n == 0 && vs_slope_deg(f, x, y) > 20.f && s + 1 < ns) continue;
        float z = vs_cup_z(f, x, y);
        if (z < f->zfloor || z > f->zfloor + 0.29f) continue;
        vr_attempt_t *a = &out->a[out->n++];
        a->tool = VS_SUCTION; a->dwell_ms = 700; a->x = x; a->y = y; a->z = z;
        a->approach_speed = 0.12f; a->press_mm = 8.f;
    }
    if (out->n == 0) return 0;                       /* nothing at all: built-in chooser */
    const char *t = "cup on tin ridge, mid-length";
    strncpy(out->note, t, 63);
    return out->n;
}
