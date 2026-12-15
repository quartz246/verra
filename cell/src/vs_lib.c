/* SPDX-License-Identifier: MIT
 * vs_lib.c - helpers for skills (common/verra_skill.h). Plain C, no I/O, no allocation.
 */
#include "../../common/verra_skill.h"
#include <math.h>

static inline float zpx(const vr_frame_t *f, int i, int j)
{
    i = i < 0 ? 0 : (i >= f->w ? f->w - 1 : i);
    j = j < 0 ? 0 : (j >= f->h ? f->h - 1 : j);
    return f->z[j * f->w + i];
}
static inline int pxi(const vr_frame_t *f, float x) { return (int)floorf((x - f->x0) / f->res); }
static inline int pxj(const vr_frame_t *f, float y) { return (int)floorf((y - f->y0) / f->res); }

float vs_z(const vr_frame_t *f, float x, float y) { return zpx(f, pxi(f, x), pxj(f, y)); }

float vs_cup_z(const vr_frame_t *f, float x, float y)
{
    int pi = pxi(f, x), pj = pxj(f, y), rr = (int)ceilf(VS_CUP_R / f->res);
    float top = -1e9f;
    for (int j = -rr; j <= rr; j++) for (int i = -rr; i <= rr; i++)
        if (hypotf((float)i, (float)j) * f->res <= VS_CUP_R) { float z = zpx(f, pi + i, pj + j); if (z > top) top = z; }
    double s = 0; int n = 0;
    for (int j = -rr; j <= rr; j++) for (int i = -rr; i <= rr; i++)
        if (hypotf((float)i, (float)j) * f->res <= VS_CUP_R) { float z = zpx(f, pi + i, pj + j); if (z > top - 0.006f) { s += z; n++; } }
    return n ? (float)(s / n) : f->zfloor;
}

static void disc_plane(const vr_frame_t *f, float x, float y, double *gx, double *gy, double *rmax)
{
    int pi = pxi(f, x), pj = pxj(f, y), rr = (int)ceilf(VS_CUP_R / f->res);
    double sxx = 0, syy = 0, sxz = 0, syz = 0, sz = 0; int n = 0;
    for (int j = -rr; j <= rr; j++) for (int i = -rr; i <= rr; i++) {
        if (hypotf((float)i, (float)j) * f->res > VS_CUP_R) continue;
        double z = zpx(f, pi + i, pj + j), a = i * f->res, b = j * f->res;
        sxx += a * a; syy += b * b; sxz += a * z; syz += b * z; sz += z; n++;
    }
    *gx = sxz / (sxx + 1e-12); *gy = syz / (syy + 1e-12);
    double mz = sz / n; *rmax = 0;
    for (int j = -rr; j <= rr; j++) for (int i = -rr; i <= rr; i++) {
        if (hypotf((float)i, (float)j) * f->res > VS_CUP_R) continue;
        double e = fabs(zpx(f, pi + i, pj + j) - (mz + *gx * i * f->res + *gy * j * f->res));
        if (e > *rmax) *rmax = e;
    }
}

float vs_slope_deg(const vr_frame_t *f, float x, float y)
{ double gx, gy, r; disc_plane(f, x, y, &gx, &gy, &r); return (float)(atan(hypot(gx, gy)) * 57.29578); }

float vs_rough_mm(const vr_frame_t *f, float x, float y)
{ double gx, gy, r; disc_plane(f, x, y, &gx, &gy, &r); return (float)(r * 1000.0); }

/* flat surface membership: 4-neighbour steps under 6 mm, starting from (x,y); bounded flood over a 0.2 m box */
#define VS_BOX 67
float vs_edge_dist(const vr_frame_t *f, float x, float y)
{
    int ci = pxi(f, x), cj = pxj(f, y);
    float best = 0.1f;
    /* walk 16 directions until a step > 6 mm or the frame border; the nearest such point is the edge */
    for (int d = 0; d < 16; d++) {
        float ux = cosf(d * 0.3926991f), uy = sinf(d * 0.3926991f), prev = zpx(f, ci, cj);
        for (float s = f->res; s < best; s += f->res) {
            int i = pxi(f, x + s * ux), j = pxj(f, y + s * uy);
            if (i < 0 || j < 0 || i >= f->w || j >= f->h) { best = s; break; }
            float z = zpx(f, i, j);
            if (fabsf(z - prev) > 0.006f) { best = s; break; }
            prev = z;
        }
    }
    return best;
}

float vs_width(const vr_frame_t *f, float x, float y, float yaw, float drop, float *cx, float *cy)
{
    float zc = vs_z(f, x, y), hgt = zc - f->zfloor;
    if (drop <= 0) { drop = hgt * 0.5f; if (drop < 0.006f) drop = 0.006f; if (drop > 0.030f) drop = 0.030f; }
    float ux = cosf(yaw), uy = sinf(yaw), e[2] = {-1, -1};
    for (int side = 0; side < 2; side++) {
        float sg = side ? -1.f : 1.f;
        for (float s = f->res; s <= 0.15f; s += f->res)
            if (vs_z(f, x + sg * s * ux, y + sg * s * uy) < zc - drop) { e[side] = s; break; }
    }
    if (e[0] < 0 || e[1] < 0) return -1;
    if (cx) *cx = x + (e[0] - e[1]) / 2 * ux;
    if (cy) *cy = y + (e[0] - e[1]) / 2 * uy;
    return e[0] + e[1];
}

float vs_finger_floor(const vr_frame_t *f, float x, float y, float yaw)
{
    float ux = cosf(yaw), uy = sinf(yaw), vx = -uy, vy = ux, m = -1e9f;
    for (float a = -VS_F_T / 2; a <= VS_F_T / 2 + 1e-6f; a += f->res)
        for (float b = -VS_F_B / 2; b <= VS_F_B / 2 + 1e-6f; b += f->res) {
            float z = vs_z(f, x + a * ux + b * vx, y + a * uy + b * vy); if (z > m) m = z;
        }
    return m;
}

int vs_patch(const vr_frame_t *f, float x, float y, vs_patch_t *out)
{
    static unsigned char seen[VS_BOX * 2 + 1][VS_BOX * 2 + 1];      /* pure enough: rewritten every call */
    static short stk[(VS_BOX * 2 + 1) * (VS_BOX * 2 + 1)][2];
    int ci = pxi(f, x), cj = pxj(f, y);
    if (zpx(f, ci, cj) < f->zfloor + 0.008f) return 0;
    for (int a = 0; a <= VS_BOX * 2; a++) for (int b = 0; b <= VS_BOX * 2; b++) seen[a][b] = 0;
    int sp = 0, n = 0; double si = 0, sj = 0, sz = 0, sxx = 0, syy = 0, sxy = 0, sxz = 0, syz = 0;
    stk[sp][0] = 0; stk[sp][1] = 0; sp++; seen[VS_BOX][VS_BOX] = 1;
    while (sp) {
        sp--; int di = stk[sp][0], dj = stk[sp][1], i = ci + di, j = cj + dj;
        float z = zpx(f, i, j);
        n++; si += di; sj += dj; sz += z;
        sxx += (double)di * di; syy += (double)dj * dj; sxy += (double)di * dj; sxz += di * z; syz += dj * z;
        int nb[4][2] = {{1,0},{-1,0},{0,1},{0,-1}};
        for (int q = 0; q < 4; q++) {
            int a = di + nb[q][0], b = dj + nb[q][1];
            if (a < -VS_BOX || a > VS_BOX || b < -VS_BOX || b > VS_BOX) continue;
            if (ci + a < 0 || cj + b < 0 || ci + a >= f->w || cj + b >= f->h) continue;
            if (seen[a + VS_BOX][b + VS_BOX]) continue;
            float z2 = zpx(f, ci + a, cj + b);
            if (fabsf(z2 - z) < 0.006f && z2 > f->zfloor + 0.008f) { seen[a + VS_BOX][b + VS_BOX] = 1; stk[sp][0] = (short)a; stk[sp][1] = (short)b; sp++; }
        }
    }
    double mi = si / n, mj = sj / n, mz = sz / n;
    double cxx = sxx / n - mi * mi, cyy = syy / n - mj * mj, cxy = sxy / n - mi * mj;
    double cxz = sxz / n - mi * mz, cyz = syz / n - mj * mz, det = cxx * cyy - cxy * cxy;
    double gx = 0, gy = 0;
    if (fabs(det) > 1e-9) { gx = (cxz * cyy - cyz * cxy) / det; gy = (cyz * cxx - cxz * cxy) / det; }
    out->area_m2 = (float)(n * f->res * f->res);
    out->cx = f->x0 + (float)((ci + mi) + 0.5) * f->res;
    out->cy = f->y0 + (float)((cj + mj) + 0.5) * f->res;
    out->zmean = (float)mz;
    out->tilt_deg = (float)(atan(hypot(gx, gy) / f->res) * 57.29578);
    /* deepest point: largest edge distance among a coarse sample of the patch */
    float best = 0;
    for (int a = -VS_BOX; a <= VS_BOX; a += 3) for (int b = -VS_BOX; b <= VS_BOX; b += 3) {
        if (!seen[a + VS_BOX][b + VS_BOX]) continue;
        float e = vs_edge_dist(f, f->x0 + (ci + a + 0.5f) * f->res, f->y0 + (cj + b + 0.5f) * f->res);
        if (e > best) best = e;
    }
    out->edge_m = best;
    return 1;
}

void vs_highest(const vr_frame_t *f, float *x, float *y, float *z)
{
    int bk = 0; for (int k = 1; k < f->w * f->h; k++) if (f->z[k] > f->z[bk]) bk = k;
    *x = f->x0 + (bk % f->w + 0.5f) * f->res; *y = f->y0 + (bk / f->w + 0.5f) * f->res; *z = f->z[bk];
}
