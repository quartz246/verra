/* SPDX-License-Identifier: MIT
 * grasp.c - see grasp.h. The rule is cell.c's pick_grasp, extended to return one candidate per patch.
 */
#include "grasp.h"
#include <math.h>
#include <string.h>
#include <stdlib.h>

#ifdef GRN_WEIGHTS
#include GRN_WEIGHTS                /* alternative weights, e.g. -DGRN_WEIGHTS='"grasp_net_weights_two.h"' */
#else
#include "grasp_net_weights.h"   /* GRN_H1, GRN_H2, grn_w1.., GRN_TRAINED */
#endif

#define FLAT_TOL 0.006f          /* patch: pixels within 6 mm of the seed */

void gr_frame_fill(gr_frame_t *f, float *s)
{
    int W = f->w, H = f->h;
    for (int pass = 0; pass < 3; pass++) {
        memcpy(s, f->z, sizeof(float) * W * H);
        int any = 0;
        for (int j = 0; j < H; j++) for (int i = 0; i < W; i++) {
            int k = j * W + i;
            if (!isnan(s[k])) continue;
            float m = -1e9f;
            if (i > 0 && !isnan(s[k-1]) && s[k-1] > m) m = s[k-1];
            if (i < W-1 && !isnan(s[k+1]) && s[k+1] > m) m = s[k+1];
            if (j > 0 && !isnan(s[k-W]) && s[k-W] > m) m = s[k-W];
            if (j < H-1 && !isnan(s[k+W]) && s[k+W] > m) m = s[k+W];
            if (m > -1e8f) f->z[k] = m; else any = 1;
        }
        if (!any) break;
    }
    for (int k = 0; k < W * H; k++) if (isnan(f->z[k])) f->z[k] = f->zfloor;
}

long gr_rule_scratch_bytes(int w, int h) { return (long)w * h * (1 + 4 * sizeof(int)) + 64; }

static const float *sort_z;
static int cmp_desc(const void *a, const void *b)
{
    float d = sort_z[*(const int *)b] - sort_z[*(const int *)a]; return (d > 0) - (d < 0);
}

/*@region vision.rule*/
int gr_rule(const gr_frame_t *f, gr_cand_t *out, int max, void *scratch)
{
    int W = f->w, H = f->h; const float *hm = f->z; float RES = f->res;
    unsigned char *used = (unsigned char *)scratch;
    int *stack = (int *)(((uintptr_t)(used + W*H) + 15) & ~(uintptr_t)15);
    int *reg = stack + W*H, *dist = reg + W*H, *order = dist + W*H;
    memset(used, 0, (size_t)W*H);
    /* pixels from the highest down: each patch is seeded at the highest pixel not used yet (cell.c), without
     * cell.c's 12-patch cap, which tilted faces (many 6 mm bands) used up before the flat tops below them */
    for (int k = 0; k < W*H; k++) order[k] = k;
    sort_z = hm; qsort(order, (size_t)W*H, sizeof(int), cmp_desc);
    int nc = 0, op = 0;
    for (int attempt = 0; nc < max; attempt++) {
        while (op < W*H && used[order[op]]) op++;
        if (op >= W*H) break;
        int bi = order[op]; float bh = hm[bi];
        /* fix vs cell.c (noise-free frames there): a seed must stand 10 mm above the floor and patch pixels 8 mm,
         * else one noisy pixel 4 mm up seeds a patch that the 6 mm tolerance grows over the whole floor */
        if (bh < f->zfloor + 0.010f) break;                     /* only the tote floor is left */
        int sp = 0, n = 0; stack[sp++] = bi; used[bi] = 2;
        while (sp) {
            int k = stack[--sp]; reg[n++] = k;
            int i = k % W, j = k / W;
            int nb[4][2] = {{i+1,j},{i-1,j},{i,j+1},{i,j-1}};
            for (int q = 0; q < 4; q++) {
                int a = nb[q][0], b = nb[q][1];
                if (a < 0 || b < 0 || a >= W || b >= H) continue;
                int kk = b*W + a;
                if (used[kk]) continue;
                if (fabsf(hm[kk] - bh) < FLAT_TOL && hm[kk] > f->zfloor + 0.008f) { used[kk] = 2; stack[sp++] = kk; }
            }
        }
        if (n >= 9) {
            /* bounding box of the patch: chamfer distance only there */
            int i0 = W, i1 = 0, j0 = H, j1 = 0;
            for (int r = 0; r < n; r++) { int i = reg[r] % W, j = reg[r] / W; if (i < i0) i0 = i; if (i > i1) i1 = i; if (j < j0) j0 = j; if (j > j1) j1 = j; }
            for (int j = j0; j <= j1; j++) for (int i = i0; i <= i1; i++) dist[j*W+i] = 0;
            for (int r = 0; r < n; r++) dist[reg[r]] = 1000;
            for (int pass = 0; pass < 2; pass++)
                for (int jj = j0; jj <= j1; jj++) for (int ii = i0; ii <= i1; ii++) {
                    int i = pass ? i1 - (ii - i0) : ii, j = pass ? j1 - (jj - j0) : jj, k = j*W+i;
                    if (!dist[k]) continue;
                    int d = dist[k], s = pass ? 1 : -1;
                    int a = i + s, b = j + s;
                    int dx = (a < i0 || a > i1) ? 0 : dist[j*W+a];
                    int dy = (b < j0 || b > j1) ? 0 : dist[b*W+i];
                    if (dx + 1 < d) d = dx + 1;
                    if (dy + 1 < d) d = dy + 1;
                    dist[k] = d;
                }
            int bk = reg[0], bd = 0;
            double cx = 0, cy = 0;
            for (int r = 0; r < n; r++) { cx += reg[r] % W; cy += reg[r] / W; }
            cx /= n; cy /= n;
            double bscore = -1e9;
            for (int r = 0; r < n; r++) {
                int k = reg[r]; double dc = hypot(k % W - cx, k / W - cy);
                double s = dist[k] - 0.15 * dc;
                if (s > bscore) { bscore = s; bk = k; bd = dist[k]; }
            }
            double clearance = bd * RES;
            if (clearance >= GR_CUP_R) {
                gr_cand_t *c = &out[nc];
                c->px = bk % W; c->py = bk / W;
                c->x = f->x0 + (c->px + 0.5f) * RES;
                c->y = f->y0 + (c->py + 0.5f) * RES;
                double zs = 0; int zn = 0;
                for (int r = 0; r < n; r++) {
                    int k = reg[r]; if (hypot(k%W - c->px, k/W - c->py) * RES <= GR_CUP_R) { zs += hm[k]; zn++; }
                }
                c->z = (float)(zs / zn); c->score = (float)clearance; c->patch = attempt;
                nc++;
            }
        }
        for (int r = 0; r < n; r++) used[reg[r]] = 1;
    }
    return nc;
}

/*@end*/

float gr_cup_z(const gr_frame_t *f, float x, float y)
{
    int W = f->w, H = f->h; float RES = f->res;
    int pi = (int)floorf((x - f->x0) / RES), pj = (int)floorf((y - f->y0) / RES);
    int rr = (int)ceilf(GR_CUP_R / RES);
    float top = -1e9f;
    for (int j = pj - rr; j <= pj + rr; j++) for (int i = pi - rr; i <= pi + rr; i++) {
        if (i < 0 || j < 0 || i >= W || j >= H) continue;
        if (hypotf((float)(i - pi), (float)(j - pj)) * RES > GR_CUP_R) continue;
        if (f->z[j*W+i] > top) top = f->z[j*W+i];
    }
    double s = 0; int n = 0;
    for (int j = pj - rr; j <= pj + rr; j++) for (int i = pi - rr; i <= pi + rr; i++) {
        if (i < 0 || j < 0 || i >= W || j >= H) continue;
        if (hypotf((float)(i - pi), (float)(j - pj)) * RES > GR_CUP_R) continue;
        float v = f->z[j*W+i]; if (v > top - FLAT_TOL) { s += v; n++; }
    }
    return n ? (float)(s / n) : f->zfloor;
}

static inline float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static inline float zat(const gr_frame_t *f, int i, int j)
{
    i = i < 0 ? 0 : (i >= f->w ? f->w - 1 : i);
    j = j < 0 ? 0 : (j >= f->h ? f->h - 1 : j);
    return f->z[j * f->w + i];
}

/*@region vision.net*/
void gr_features(const gr_frame_t *f, int px, int py, float zc, float *feat)
{
    int k = 0;
    /* fine: 16x16 heights relative to zc, +-30 mm */
    for (int j = 0; j < GR_FINE; j++) for (int i = 0; i < GR_FINE; i++)
        feat[k++] = clampf((zat(f, px - GR_FINE/2 + i, py - GR_FINE/2 + j) - zc) / 0.03f, -1.f, 1.f);
    /* coarse: 8x8 cells of 4x4 pixels (96 mm window), mean height relative to zc, +-60 mm */
    for (int j = 0; j < GR_COARSE; j++) for (int i = 0; i < GR_COARSE; i++) {
        float s = 0;
        for (int b = 0; b < GR_POOL; b++) for (int a = 0; a < GR_POOL; a++)
            s += zat(f, px - GR_COARSE*GR_POOL/2 + i*GR_POOL + a, py - GR_COARSE*GR_POOL/2 + j*GR_POOL + b);
        feat[k++] = clampf((s / (GR_POOL*GR_POOL) - zc) / 0.06f, -1.f, 1.f);
    }
    /* scalars over the cup disc: plane fit (tilt, residual), share of pixels within 6 mm, height above floor */
    int rr = (int)ceilf(GR_CUP_R / f->res);
    double sx=0, sy=0, sz=0, sxx=0, syy=0, sxz=0, syz=0; int n = 0, near = 0; float top = -1e9f;
    for (int j = -rr; j <= rr; j++) for (int i = -rr; i <= rr; i++) {
        if (hypotf((float)i, (float)j) * f->res > GR_CUP_R) continue;
        float z = zat(f, px + i, py + j), x = i * f->res, y = j * f->res;
        sx += x; sy += y; sz += z; sxx += x*x; syy += y*y; sxz += x*z; syz += y*z; n++;
        if (fabsf(z - zc) < FLAT_TOL) near++;
        if (z > top) top = z;
    }
    /* symmetric disc: sx = sy = sxy = 0 up to rounding */
    double gx = (sxz - sx*sz/n) / (sxx - sx*sx/n + 1e-12), gy = (syz - sy*sz/n) / (syy - sy*sy/n + 1e-12), mz = sz / n;
    double rmax = 0;
    for (int j = -rr; j <= rr; j++) for (int i = -rr; i <= rr; i++) {
        if (hypotf((float)i, (float)j) * f->res > GR_CUP_R) continue;
        double z = zat(f, px + i, py + j), e = fabs(z - (mz + gx * i * f->res + gy * j * f->res));
        if (e > rmax) rmax = e;
    }
    feat[k++] = clampf((float)(atan(hypot(gx, gy)) / 0.7854), 0.f, 2.f);   /* tilt / 45 deg */
    feat[k++] = clampf((float)(rmax / 0.006), 0.f, 3.f);                   /* residual / 6 mm */
    feat[k++] = (float)near / n;
    feat[k++] = clampf((zc - f->zfloor) / 0.25f, -0.5f, 2.f);
    feat[k++] = clampf((top - zc) / 0.015f, -1.f, 3.f);
    /* distance to the frame border, metres / 0.05 */
    float bd = fminf(fminf((float)px, (float)(f->w - 1 - px)), fminf((float)py, (float)(f->h - 1 - py))) * f->res;
    feat[k++] = clampf(bd / 0.05f, 0.f, 2.f);
    /* wider roughness (48 mm disc) and how far the flat surface runs each way: a centre-of-mass proxy that fixed
     * the heavy tin (A/B Dec 13: held-out first try 65.6% -> 70.0%, car parts equal) */
    {
        int r2 = (int)ceilf(0.024f / f->res); double rm = 0;
        for (int j = -r2; j <= r2; j++) for (int i = -r2; i <= r2; i++) {
            if (hypotf((float)i, (float)j) * f->res > 0.024f) continue;
            double z = zat(f, px + i, py + j), e = fabs(z - (mz + gx * i * f->res + gy * j * f->res));
            if (e > rm) rm = e;
        }
        feat[k++] = clampf((float)(rm / 0.010), 0.f, 3.f);
        float ext[8];
        for (int d = 0; d < 8; d++) {
            float ux = cosf(d * 0.7853982f), uy = sinf(d * 0.7853982f), prev = zat(f, px, py), s;
            for (s = f->res; s < 0.15f; s += f->res) {
                float z = zat(f, px + (int)lrintf(s * ux / f->res), py + (int)lrintf(s * uy / f->res));
                if (fabsf(z - prev) > 0.006f) break;
                prev = z;
            }
            ext[d] = s;
        }
        float mn = 1, mx = 0, as = 0;
        for (int d = 0; d < 8; d++) { if (ext[d] < mn) mn = ext[d]; if (ext[d] > mx) mx = ext[d]; }
        for (int d = 0; d < 4; d++) { float a = fabsf(ext[d] - ext[d + 4]); if (a > as) as = a; }
        feat[k++] = mn / 0.15f; feat[k++] = mx / 0.15f; feat[k++] = as / 0.15f;
    }
}

int gr_net_cands(const gr_frame_t *f, int stride, gr_cand_t *out, int max, void *scratch)
{
    int n = gr_rule(f, out, max < 8 ? max : 8, scratch);
    int W = f->w, H = f->h, m = 6;
    for (int j = m; j < H - m && n < max; j += stride)
        for (int i = m; i < W - m && n < max; i += stride) {
            if (f->z[j*W+i] < f->zfloor + 0.008f) continue;
            gr_cand_t *c = &out[n++];
            c->px = i; c->py = j;
            c->x = f->x0 + (i + 0.5f) * f->res; c->y = f->y0 + (j + 0.5f) * f->res;
            c->z = gr_cup_z(f, c->x, c->y); c->score = 0; c->patch = -1;
        }
    return n;
}

int gr_net_loaded(void) { return GRN_TRAINED; }

float gr_net_eval(const float *x)
{
    float h1[GRN_H1], h2[GRN_H2];
    for (int o = 0; o < GRN_H1; o++) {
        const float *w = &grn_w1[o * GR_NFEAT]; float s = grn_b1[o];
        for (int i = 0; i < GR_NFEAT; i++) s += w[i] * x[i];
        h1[o] = s > 0 ? s : 0;
    }
    for (int o = 0; o < GRN_H2; o++) {
        const float *w = &grn_w2[o * GRN_H1]; float s = grn_b2[o];
        for (int i = 0; i < GRN_H1; i++) s += w[i] * h1[i];
        h2[o] = s > 0 ? s : 0;
    }
    float s = grn_b3;
    for (int i = 0; i < GRN_H2; i++) s += grn_w3[i] * h2[i];
    return 1.f / (1.f + expf(-s));
}

int gr_net_score(const gr_frame_t *f, gr_cand_t *c, int n, float *feat)
{
    int best = -1; float bs = -1;
    for (int k = 0; k < n; k++) {
        gr_features(f, c[k].px, c[k].py, c[k].z, feat);
        c[k].score = gr_net_eval(feat);
        if (c[k].score > bs) { bs = c[k].score; best = k; }
    }
    return best;
}

/*@end*/

/*@region vision.rule2*/
/* ------------------------------------------------------------------ rule2: a stronger hand-written chooser
 * (the scripted operator's policy without the click error, CONTRACT A/B control). Frame only:
 * 3x3 smoothing; flat = 8 mm above the floor and every neighbour step under 1.2 mm; connected flat surfaces;
 * cup fits where the city-block distance to the surface edge is >= 6 px (18 mm); per surface the cup-fit point
 * nearest the surface centroid; surfaces ranked by cup-fit area x (1 + 3 x height above floor); surfaces with
 * no cup-fit point come last (their point nearest the centroid). */
#define R2_MAXREG 8192
static int r2_n[R2_MAXREG], r2_fit[R2_MAXREG], r2_bk[R2_MAXREG];
static double r2_si[R2_MAXREG], r2_sj[R2_MAXREG], r2_sh[R2_MAXREG], r2_bd[R2_MAXREG];

typedef struct { float score; int reg; } r2s_t;
static int cmp_r2(const void *a, const void *b)
{ float d = ((const r2s_t *)b)->score - ((const r2s_t *)a)->score; return (d > 0) - (d < 0); }

int gr_rule2(const gr_frame_t *f, gr_cand_t *out, int max, void *scratch)
{
    int W = f->w, H = f->h, N = W * H;
    unsigned char *flat = (unsigned char *)scratch;
    int *lab = (int *)(((uintptr_t)(flat + N) + 15) & ~(uintptr_t)15);
    int *dist = lab + N, *stack = dist + N;
    float *zs = (float *)(stack + N);
    for (int j = 0; j < H; j++) for (int i = 0; i < W; i++) {
        float s = 0;
        for (int b = -1; b <= 1; b++) for (int a = -1; a <= 1; a++) s += zat(f, i + a, j + b);
        zs[j*W+i] = s / 9.f;
    }
    for (int j = 0; j < H; j++) for (int i = 0; i < W; i++) {
        int k = j*W+i; float z = zs[k];
        int ok = z > f->zfloor + 0.008f;
        if (ok && i > 0     && fabsf(zs[k-1] - z) >= 0.0012f) ok = 0;
        if (ok && i < W - 1 && fabsf(zs[k+1] - z) >= 0.0012f) ok = 0;
        if (ok && j > 0     && fabsf(zs[k-W] - z) >= 0.0012f) ok = 0;
        if (ok && j < H - 1 && fabsf(zs[k+W] - z) >= 0.0012f) ok = 0;
        flat[k] = (unsigned char)ok; lab[k] = -1;
    }
    /* city-block distance to the nearest non-flat pixel or the border, capped at 8 */
    for (int k = 0; k < N; k++) dist[k] = flat[k] ? 8 : 0;
    for (int j = 0; j < H; j++) for (int i = 0; i < W; i++) {
        int k = j*W+i; if (!dist[k]) continue;
        int d = dist[k], l = i ? dist[k-1] : 0, u = j ? dist[k-W] : 0;
        if (l + 1 < d) d = l + 1;
        if (u + 1 < d) d = u + 1;
        dist[k] = d;
    }
    for (int j = H - 1; j >= 0; j--) for (int i = W - 1; i >= 0; i--) {
        int k = j*W+i; if (!dist[k]) continue;
        int d = dist[k], r = i < W - 1 ? dist[k+1] : 0, dn = j < H - 1 ? dist[k+W] : 0;
        if (r + 1 < d) d = r + 1;
        if (dn + 1 < d) d = dn + 1;
        dist[k] = d;
    }
    int nreg = 0;
    for (int k0 = 0; k0 < N && nreg < R2_MAXREG; k0++) {
        if (!flat[k0] || lab[k0] >= 0) continue;
        int sp = 0; stack[sp++] = k0; lab[k0] = nreg;
        r2_n[nreg] = 0; r2_si[nreg] = r2_sj[nreg] = r2_sh[nreg] = 0;
        while (sp) {
            int k = stack[--sp], i = k % W, j = k / W;
            r2_n[nreg]++; r2_si[nreg] += i; r2_sj[nreg] += j; r2_sh[nreg] += zs[k];
            int nb[4] = { i > 0 ? k-1 : -1, i < W-1 ? k+1 : -1, j > 0 ? k-W : -1, j < H-1 ? k+W : -1 };
            for (int q = 0; q < 4; q++) { int kk = nb[q]; if (kk >= 0 && flat[kk] && lab[kk] < 0) { lab[kk] = nreg; stack[sp++] = kk; } }
        }
        nreg++;
    }
    for (int r = 0; r < nreg; r++) { r2_fit[r] = 0; r2_bk[r] = -1; r2_bd[r] = 1e30; }
    /* pass 1: cup-fit points nearest the centroid */
    for (int k = 0; k < N; k++) {
        int r = lab[k]; if (r < 0 || dist[k] < 6) continue;
        double ci = r2_si[r] / r2_n[r], cj = r2_sj[r] / r2_n[r];
        double d = (k % W - ci) * (k % W - ci) + (k / W - cj) * (k / W - cj);
        r2_fit[r]++; if (d < r2_bd[r]) { r2_bd[r] = d; r2_bk[r] = k; }
    }
    /* pass 2: surfaces without a cup-fit point: their pixel nearest the centroid */
    for (int k = 0; k < N; k++) {
        int r = lab[k]; if (r < 0 || r2_fit[r]) continue;
        double ci = r2_si[r] / r2_n[r], cj = r2_sj[r] / r2_n[r];
        double d = (k % W - ci) * (k % W - ci) + (k / W - cj) * (k / W - cj);
        if (d < r2_bd[r]) { r2_bd[r] = d; r2_bk[r] = k; }
    }
    r2s_t *sc = (r2s_t *)stack;           /* reuse: nreg <= N */
    int ns = 0;
    for (int r = 0; r < nreg; r++) {
        if (r2_n[r] < 30 || r2_bk[r] < 0) continue;
        double h = r2_sh[r] / r2_n[r] - f->zfloor;
        sc[ns].reg = r;
        sc[ns].score = r2_fit[r] ? (float)(r2_fit[r] * (1 + 3 * h)) : (float)(-1.0 / r2_n[r]);
        ns++;
    }
    qsort(sc, (size_t)ns, sizeof sc[0], cmp_r2);
    int nc = 0;
    for (int q = 0; q < ns && nc < max; q++) {
        int k = r2_bk[sc[q].reg];
        gr_cand_t *c = &out[nc++];
        c->px = k % W; c->py = k / W;
        c->x = f->x0 + (c->px + 0.5f) * f->res; c->y = f->y0 + (c->py + 0.5f) * f->res;
        c->z = gr_cup_z(f, c->x, c->y); c->score = sc[q].score; c->patch = q;
    }
    return nc;
}

/*@end*/

/*@region vision.fingers*/
/* ------------------------------------------------------------------ two-finger grasp candidates (v1.5, L3)
 * From the height map only. For a seed on an item (every 4 px, 10 mm above the floor) and 8 closing directions,
 * walk out both ways until the surface drops by `drop` below the seed height: those are the item's two edges.
 * Keep the narrowest direction whose width fits the opening and where both fingers (thickness GR_F_T, breadth
 * GR_F_B, 10 mm outside each edge) find room down to the tip height. Grasp centre = midway between the edges.
 * Score: higher items first (fewer neighbours to hit), then narrower. */
static float zmax_rect(const gr_frame_t *f, float cx, float cy, float ux, float uy, float hl, float hw)
{
    float vx = -uy, vy = ux, m = -1e9f;
    for (float a = -hl; a <= hl + 1e-6f; a += f->res)
        for (float b = -hw; b <= hw + 1e-6f; b += f->res) {
            float x = cx + a * ux + b * vx, y = cy + a * uy + b * vy;
            int i = (int)floorf((x - f->x0) / f->res), j = (int)floorf((y - f->y0) / f->res);
            float z = zat(f, i, j); if (z > m) m = z;
        }
    return m;
}

/* outward normal of the item's outline at (x,y): Sobel on the mask "height >= thr", 5x5 */
static int edge_normal(const gr_frame_t *f, float x, float y, float thr, float *nx, float *ny)
{
    int pi = (int)floorf((x - f->x0) / f->res), pj = (int)floorf((y - f->y0) / f->res);
    float gx = 0, gy = 0;
    for (int b = -2; b <= 2; b++) for (int a = -2; a <= 2; a++) {
        float m = zat(f, pi + a, pj + b) >= thr ? 1.f : 0.f;
        gx += a * m * (3 - abs(b)); gy += b * m * (3 - abs(a));
    }
    float n = hypotf(gx, gy); if (n < 1e-6f) return 0;
    *nx = -gx / n; *ny = -gy / n; return 1;     /* points from inside (mask) to outside */
}

static float walk(const gr_frame_t *f, float x0, float y0, float ux, float uy, float zc, float drop, float maxs)
{
    for (float s = f->res; s <= maxs; s += f->res) {
        int pi = (int)floorf((x0 + s * ux - f->x0) / f->res), pj = (int)floorf((y0 + s * uy - f->y0) / f->res);
        if (zat(f, pi, pj) < zc - drop) return s;
    }
    return -1;
}

int gr_fingers(const gr_frame_t *f, gr_fcand_t *out, int max)
{
    int W = f->w, H = f->h, n = 0;
    float res = f->res;
    const float cosmax = 0.93969262f;          /* edge normal within 20 deg of the closing direction */
    for (int j = 4; j < H - 4; j += 4) for (int i = 4; i < W - 4; i += 4) {
        float zc = 0; for (int b = -1; b <= 1; b++) for (int a = -1; a <= 1; a++) zc += zat(f, i + a, j + b); zc /= 9.f;
        float hgt = zc - f->zfloor;
        if (hgt < 0.010f) continue;
        float drop = hgt * 0.5f; if (drop < 0.006f) drop = 0.006f; if (drop > 0.030f) drop = 0.030f;
        float depth = hgt - 0.004f; if (depth > 0.025f) depth = 0.025f;
        float zt = zc - depth;
        float x0 = f->x0 + (i + 0.5f) * res, y0 = f->y0 + (j + 0.5f) * res;
        gr_fcand_t best; best.open = 1e9f; best.score = -1e9f;
        for (int d = 0; d < 16; d++) {
            float yaw = d * 0.19634954f, ux = cosf(yaw), uy = sinf(yaw);
            float e0 = walk(f, x0, y0, ux, uy, zc, drop, 0.055f), e1 = walk(f, x0, y0, -ux, -uy, zc, drop, 0.055f);
            if (e0 < 0 || e1 < 0) continue;
            float w = e0 + e1;
            if (w < 0.008f || w > GR_F_MAXOPEN - 0.020f) continue;
            /* antipodal: both edge normals along the closing direction */
            float nx, ny, thr = zc - drop;
            if (!edge_normal(f, x0 + (e0 - res) * ux, y0 + (e0 - res) * uy, thr, &nx, &ny) || nx * ux + ny * uy < cosmax) continue;
            if (!edge_normal(f, x0 - (e1 - res) * ux, y0 - (e1 - res) * uy, thr, &nx, &ny) || -(nx * ux + ny * uy) < cosmax) continue;
            float cx = x0 + (e0 - e1) / 2 * ux, cy = y0 + (e0 - e1) / 2 * uy;
            float open = w + 0.020f, c = open / 2 + GR_F_T / 2;
            if (zmax_rect(f, cx + c * ux, cy + c * uy, ux, uy, GR_F_T / 2, GR_F_B / 2) > zt) continue;
            if (zmax_rect(f, cx - c * ux, cy - c * uy, ux, uy, GR_F_T / 2, GR_F_B / 2) > zt) continue;
            /* along the jaw (perpendicular): how far the item runs each way; grip near its middle (centre of mass) */
            float a0 = walk(f, cx, cy, -uy, ux, zc, drop, 0.20f), a1 = walk(f, cx, cy, uy, -ux, zc, drop, 0.20f);
            if (a0 < 0) a0 = 0.20f;
            if (a1 < 0) a1 = 0.20f;
            float sc = 3.f * hgt - open - 3.f * fabsf(a0 - a1);
            if (sc > best.score) { best.x = cx; best.y = cy; best.z = zt; best.yaw = yaw; best.open = open; best.score = sc; }
        }
        if (best.score < -1e8f) continue;
        /* keep the list sorted, at most max, no two within 15 mm */
        int dup = -1;
        for (int k = 0; k < n; k++) if (hypotf(out[k].x - best.x, out[k].y - best.y) < 0.015f) { dup = k; break; }
        if (dup >= 0) { if (best.score <= out[dup].score) continue; for (int k = dup; k < n - 1; k++) out[k] = out[k+1]; n--; }
        int pos = n; while (pos > 0 && out[pos-1].score < best.score) pos--;
        if (pos >= max) continue;
        if (n < max) n++;
        for (int k = n - 1; k > pos; k--) out[k] = out[k-1];
        out[pos] = best;
    }
    return n;
}
/*@end*/
