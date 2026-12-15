/* heavy_sack_v2 - sack of grit: 220 x 150 x <=70 mm, porous woven, 1.6 kg, lying flat and overlapping.
 * Suction only (a 150 mm sack does not fit the 110 mm fingers). v1 described "cup on the centre of mass, press
 * deep, dwell long" but ranked the built-in's picks first and pressed only 3 mm. v2: segment each sack's crown,
 * estimate its centre of mass from the whole flat patch it belongs to (falls back to the crown centroid), prefer
 * exposed, high, untilted sacks, put the cup at the flattest spot next to that centre; press deep, dwell max.
 * The built-in's suction picks only fill the remaining slots.
 */
#include "verra_skill.h"
#include <math.h>
#include <string.h>

#define MAXP 49152
#define SACK_A 0.033f

static void put(const vr_frame_t *f, vr_plan_t *out, float x, float y)
{
    float m = VS_CUP_R + 0.004f;
    x = fminf(fmaxf(x, f->tx0 + m), f->tx1 - m);
    y = fminf(fmaxf(y, f->ty0 + m), f->ty1 - m);
    float z = fminf(fmaxf(vs_cup_z(f, x, y), f->zfloor), f->zfloor + 0.29f);
    vr_attempt_t *a = &out->a[out->n++];
    memset(a, 0, sizeof *a);
    a->tool = VS_SUCTION; a->nudge_first = 0; a->dwell_ms = 1500;
    a->x = x; a->y = y; a->z = z; a->yaw = 0; a->open = 0;
    a->approach_speed = 0.08f; a->press_mm = 12.0f;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    const int di[4] = {1, -1, 0, 0}, dj[4] = {0, 0, 1, -1};
    uint8_t lab[MAXP]; uint16_t q[MAXP];
    float sx[8], sy[8], ss[8]; int sl[8], ns = 0;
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
    for (int k = 0; k < 8; k++) {
        int bi = -1; float bz = -1e9f;
        for (int p = 0; p < W * H; p++) {
            if (lab[p]) continue;
            float z = f->z[(p / W) * s * f->w + (p % W) * s];
            if (z > bz) { bz = z; bi = p; }
        }
        if (bi < 0) break;
        int qh = 0, qt = 0; double ax = 0, ay = 0; int cnt = 0;
        q[qt++] = (uint16_t)bi; lab[bi] = (uint8_t)(k + 1);
        while (qh < qt) {
            int p = q[qh++], i = p % W, j = p / W;
            float z = f->z[j * s * f->w + i * s];
            ax += i; ay += j; cnt++;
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
        float expo = 0.5f;
        vs_patch_t pt;                                                 /* whole sack top -> centre of mass */
        if (vs_patch(f, cx, cy, &pt) && pt.area_m2 > 0.012f && pt.area_m2 < 0.045f &&
            hypotf(pt.cx - cx, pt.cy - cy) < 0.07f && fabsf(vs_z(f, pt.cx, pt.cy) - pt.zmean) < 0.025f) {
            cx = pt.cx; cy = pt.cy; expo = fminf(pt.area_m2 / SACK_A, 1.f);
        }
        float best = 1e9f, px = cx, py = cy;                          /* flattest spot near the centre */
        for (int b = -4; b <= 4; b++) for (int a = -4; a <= 4; a++) {
            float x = cx + a * 0.003f, y = cy + b * 0.003f;
            if (vs_z(f, x, y) < f->zfloor + 0.010f) continue;
            float sc = vs_slope_deg(f, x, y) / 15.f + vs_rough_mm(f, x, y) / 3.f + hypotf(x - cx, y - cy) / 0.010f;
            if (sc < best) { best = sc; px = x; py = y; }
        }
        float sl_deg = vs_slope_deg(f, px, py);
        sx[ns] = px; sy[ns] = py; sl[ns] = k + 1;
        ss[ns] = 10.f + expo + 3.f * (bz - f->zfloor) - sl_deg / 20.f - (sl_deg > 22.f ? 2.f : 0.f);
        ns++;
    }
    /* Pool: our sack centres first (score >= ~7), then the built-in's suction picks (score 0..1). Greedy with
     * a penalty for being near an earlier attempt or on an already-tried sack (a miss disturbs it). */
    float px[VS_MAX_CANDS + 8], py[VS_MAX_CANDS + 8], ps[VS_MAX_CANDS + 8]; int np = 0, tl[VS_MAX_ATTEMPTS];
    for (int t = 0; t < ns; t++) { px[np] = sx[t]; py[np] = sy[t]; ps[np] = ss[t]; np++; }
    for (int i = 0; i < n && i < VS_MAX_CANDS; i++) if (c[i].tool == VS_SUCTION) {
        px[np] = c[i].x; py[np] = c[i].y; ps[np] = c[i].score; np++;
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
                if (hypotf(out->a[t].x - px[i], out->a[t].y - py[i]) < 0.09f) sc -= 20.f;
                if (l && tl[t] == l) sc -= 10.f;
            }
            if (sc > bs) { bs = sc; bi = i; bl = l; }
        }
        if (bi < 0) break;
        tl[out->n] = bl; put(f, out, px[bi], py[bi]);
        ps[bi] = -1e9f;
    }
    if (out->n == 0) { float x, y, z; vs_highest(f, &x, &y, &z); put(f, out, x, y); }
    const char *m = "sack centre of mass, deep press, long dwell";
    for (int i = 0; m[i] && i < 63; i++) { out->note[i] = m[i]; out->note[i + 1] = 0; }
    return out->n;
}
