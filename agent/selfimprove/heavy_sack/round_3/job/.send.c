/* heavy_sack_v2 - sack of grit: 220 x 150 x <=70 mm, porous woven, 1.6 kg, lying flat and overlapping.
 * Fingers cannot span a 150 mm sack (max open 110 mm), so suction only. A 1.6 kg load peels off the cup unless
 * the cup sits close to the centre of mass, and the porous weave leaks unless the cup is pressed in and given
 * time to settle - so v1 thought, but gate runs at 1.5 / 3 / 12 mm press showed no gain over 3 mm. What v1
 * misses: it trusts the built-in's picks, which often land on sacks leaning on the pile (too tilted for a cup
 * that comes straight down). v2 moves each pick to the flattest nearby spot and ranks tilted/wrinkled ones last.
 */
#include "../../../common/verra_skill.h"
#include <math.h>
#include <string.h>

#define MAXP 49152

static void put(const vr_frame_t *f, vr_plan_t *out, float x, float y)
{
    float m = VS_CUP_R + 0.004f;
    x = fminf(fmaxf(x, f->tx0 + m), f->tx1 - m);
    y = fminf(fmaxf(y, f->ty0 + m), f->ty1 - m);
    float z = fminf(fmaxf(vs_cup_z(f, x, y), f->zfloor), f->zfloor + 0.29f);
    vr_attempt_t *a = &out->a[out->n++];
    memset(a, 0, sizeof *a);
    a->tool = VS_SUCTION; a->nudge_first = 0; a->dwell_ms = 1200;
    a->x = x; a->y = y; a->z = z; a->yaw = 0; a->open = 0;
    a->approach_speed = 0.12f; a->press_mm = 3.0f;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    uint8_t lab[MAXP]; uint16_t q[MAXP];
    float sx[4], sy[4], cxs[4], cys[4]; int ns = 0;
    int s = 1; while ((f->w / s) * (f->h / s) > MAXP) s++;
    int W = f->w / s, H = f->h / s; float r = f->res * s;
    out->n = 0;
    memset(lab, 0, (size_t)(W * H));
    for (int j = 0; j < H; j++) for (int i = 0; i < W; i++) {          /* block floor, walls, NaN */
        float x = f->x0 + (i * s + 0.5f) * f->res, y = f->y0 + (j * s + 0.5f) * f->res;
        float z = f->z[(j * s) * f->w + i * s];
        if (!(z == z) || z < f->zfloor + 0.010f || x < f->tx0 + 0.015f || x > f->tx1 - 0.015f ||
            y < f->ty0 + 0.015f || y > f->ty1 - 0.015f) lab[j * W + i] = 255;
    }
    for (int k = 0; k < 8 && ns < 4; k++) {
        int bi = -1; float bz = -1e9f;
        for (int p = 0; p < W * H; p++) {
            if (lab[p]) continue;
            float z = f->z[(p / W) * s * f->w + (p % W) * s];
            if (z <= bz) continue;
            float x = f->x0 + ((p % W) * s + 0.5f) * f->res, y = f->y0 + ((p / W) * s + 0.5f) * f->res;
            int near = 0;
            for (int t = 0; t < ns; t++) if (hypotf(x - cxs[t], y - cys[t]) < 0.07f) near = 1;
            if (near) { lab[p] = 254; continue; }
            bz = z; bi = p;
        }
        if (bi < 0) break;
        int qh = 0, qt = 0; double ax = 0, ay = 0; int cnt = 0;
        q[qt++] = (uint16_t)bi; lab[bi] = (uint8_t)(k + 1);
        while (qh < qt) {
            int p = q[qh++], i = p % W, j = p / W;
            float z = f->z[j * s * f->w + i * s];
            ax += i; ay += j; cnt++;
            const int di[4] = {1, -1, 0, 0}, dj[4] = {0, 0, 1, -1};
            for (int d = 0; d < 4; d++) {
                int ii = i + di[d], jj = j + dj[d];
                if (ii < 0 || jj < 0 || ii >= W || jj >= H) continue;
                int pp = jj * W + ii; if (lab[pp]) continue;
                float zz = f->z[jj * s * f->w + ii * s];
                if (fabsf(zz - z) > 0.005f * s || zz < bz - 0.015f) continue;
                lab[pp] = (uint8_t)(k + 1); q[qt++] = (uint16_t)pp;
            }
        }
        if (cnt * r * r < 0.0015f) continue;                           /* a corner peeking out: skip */
        float cx = f->x0 + ((float)(ax / cnt) * s + 0.5f) * f->res;
        float cy = f->y0 + ((float)(ay / cnt) * s + 0.5f) * f->res;
        float best = 1e9f, px = cx, py = cy;                          /* flattest spot near the centroid */
        for (int dj = -4; dj <= 4; dj++) for (int di = -4; di <= 4; di++) {
            float x = cx + di * 0.003f, y = cy + dj * 0.003f;
            int ii = (int)((x - f->x0) / r), jj = (int)((y - f->y0) / r);
            if (ii < 0 || jj < 0 || ii >= W || jj >= H || lab[jj * W + ii] != k + 1) continue;
            float sc = vs_slope_deg(f, x, y) / 15.f + vs_rough_mm(f, x, y) / 3.f + hypotf(x - cx, y - cy) / 0.012f;
            if (sc < best) { best = sc; px = x; py = y; }
        }
        cxs[ns] = cx; cys[ns] = cy; sx[ns] = px; sy[ns] = py; ns++;
    }
    /* A miss disturbs the sack it hit, so later attempts on this (stale) frame must go to OTHER sacks.
     * Pool: the built-in's suction picks plus our crown centroids (low prior); greedy, best first, with a
     * strong penalty for being near an earlier attempt or on an already-tried crown. */
    float px[VS_MAX_CANDS + 4], py[VS_MAX_CANDS + 4], ps[VS_MAX_CANDS + 4]; int np = 0, tl[VS_MAX_ATTEMPTS];
    float lo = 1.f;
    for (int i = 0; i < n && i < VS_MAX_CANDS; i++) if (c[i].tool == VS_SUCTION) {
        px[np] = c[i].x; py[np] = c[i].y; ps[np] = c[i].score; if (c[i].score < lo) lo = c[i].score; np++;
    }
    for (int t = 0; t < ns; t++) { px[np] = sx[t]; py[np] = sy[t]; ps[np] = lo - 0.05f - 0.01f * t; np++; }
    /* The straight-down cup cannot seal on a leaning sack (field: picks on the steep pile tops never held).
     * Move every candidate to the flattest spot within ~6 mm at the same height, then rank tilt and wrinkles down. */
    for (int i = 0; i < np; i++) {
        float ox = px[i], oy = py[i], oz = vs_z(f, ox, oy), best = 1e9f;
        for (int b = -2; b <= 2; b++) for (int a = -2; a <= 2; a++) {
            float x = ox + a * 0.003f, y = oy + b * 0.003f;
            if (fabsf(vs_z(f, x, y) - oz) > 0.006f) continue;
            float sc = vs_slope_deg(f, x, y) / 10.f + vs_rough_mm(f, x, y) / 2.f + hypotf(x - ox, y - oy) / 0.015f;
            if (sc < best) { best = sc; px[i] = x; py[i] = y; }
        }
        float sl = vs_slope_deg(f, px[i], py[i]), ro = vs_rough_mm(f, px[i], py[i]);
        if (sl > 12.f) ps[i] -= (sl - 12.f) / 5.f;
        if (ro > 2.5f) ps[i] -= (ro - 2.5f);
    }
    for (int k = 0; k < VS_MAX_ATTEMPTS; k++) {
        int bi = -1, bl = 0; float bs = -1e9f;
        for (int i = 0; i < np; i++) {
            if (ps[i] < -1e8f) continue;
            int ii = (int)((px[i] - f->x0) / r), jj = (int)((py[i] - f->y0) / r), l = 0;
            if (ii >= 0 && jj >= 0 && ii < W && jj < H) l = lab[jj * W + ii];
            if (l > 8) l = 0;
            float sc = ps[i];
            for (int t = 0; t < out->n; t++) {
                if (hypotf(out->a[t].x - px[i], out->a[t].y - py[i]) < 0.09f) sc -= 2.f;
                if (l && tl[t] == l) sc -= 1.f;
            }
            if (sc > bs) { bs = sc; bi = i; bl = l; }
        }
        if (bi < 0) break;
        tl[out->n] = bl; put(f, out, px[bi], py[bi]);
        ps[bi] = -1e9f;
    }
    if (out->n == 0) { float x, y, z; vs_highest(f, &x, &y, &z); put(f, out, x, y); }
    const char *m = "flat-face picks spread over sacks, tilted ranked last";
    for (int i = 0; m[i] && i < 63; i++) { out->note[i] = m[i]; out->note[i + 1] = 0; }
    return out->n;
}
