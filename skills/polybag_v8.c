/* polybag_v3 - crumpled polybags (0.30 kg, ~200 x 150 mm, soft, wrinkled, overlapping).
 * Gate evidence: 28 / 36 / 50 mm cups gave ~6 / ~35 / 25 % first-try holds, so the built-in cup is the right
 * size and no tool ships. Each spot holds about one time in three, so the built-in ladder (two cup tries,
 * then fingers that cannot open around a 150 mm bag) gives up too soon. This program plans six cup tries,
 * alternating the net's best spot with our smoothest, highest, mid-bag spot, each on a different part of the
 * pile, presses gently and lets the vacuum settle. A tool3 suction cup, if present, is used the same way.
 * Bounded work: coarse height scan, own plane fit on <= ~100 points, deep checks on the best 8.
 */
#include "../common/verra_skill.h"
#include <math.h>
#include <string.h>

#define NH 40
#define NK 8

typedef struct { float x, y, s; } pt_t;

static int put(pt_t *v, int nv, int cap, float x, float y, float s)
{
    if (nv == cap && s <= v[cap - 1].s) return nv;
    int at = nv < cap ? nv++ : cap - 1;
    v[at].x = x; v[at].y = y; v[at].s = s;
    for (int q = at; q > 0 && v[q].s > v[q - 1].s; q--) { pt_t t = v[q]; v[q] = v[q - 1]; v[q - 1] = t; }
    return nv;
}

/* plane fit over a disc of radius R at (x,y): largest deviation (mm), tilt (deg) */
static float disc_rough(const vr_frame_t *f, float x, float y, float R, float *tilt)
{
    int ci = (int)floorf((x - f->x0) / f->res), cj = (int)floorf((y - f->y0) / f->res);
    int rp = (int)(R / f->res) + 1;
    float sz = 0, sxz = 0, syz = 0, sxx = 0, syy = 0; int cnt = 0;
    for (int pass = 0; pass < 2; pass++) {
        float a = cnt ? sz / cnt : 0, b = sxx > 0 ? sxz / sxx : 0, c = syy > 0 ? syz / syy : 0, dev = 0;
        for (int j = cj - rp; j <= cj + rp; j++)
            for (int i = ci - rp; i <= ci + rp; i++) {
                if (i < 0 || j < 0 || i >= f->w || j >= f->h) continue;
                float dx = (i - ci) * f->res, dy = (j - cj) * f->res;
                if (dx * dx + dy * dy > R * R) continue;
                float z = f->z[j * f->w + i];
                if (pass == 0) { sz += z; sxz += dx * z; syz += dy * z; sxx += dx * dx; syy += dy * dy; cnt++; }
                else { float d = fabsf(z - (a + b * dx + c * dy)); if (d > dev) dev = d; }
            }
        if (pass == 1) { *tilt = atanf(hypotf(b, c)) * 57.3f; return cnt < 5 ? 99.f : dev * 1000.f; }
    }
    return 99.f;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    pt_t hi[NH], top[NK]; int nh = 0, nt = 0;
    memset(out, 0, sizeof(*out));
    if (n > VS_MAX_CANDS) n = VS_MAX_CANDS;
    const vs_tool3_t *t3 = f->tool3;
    int own = t3 && t3->family == VS_FAM_SUCTION && t3->cup_d > 0.01f;
    float R = own ? 0.5f * t3->cup_d : VS_CUP_R;
    const float m = 0.025f, step = 0.015f;
    float zmax = f->zfloor;
    for (float y = f->ty0 + m; y <= f->ty1 - m; y += step)                /* 1: coarse heights */
        for (float x = f->tx0 + m; x <= f->tx1 - m; x += step) {
            float z = vs_z(f, x, y);
            if (z > zmax) zmax = z;
            if (z - f->zfloor < 0.012f) continue;
            nh = put(hi, nh, NH, x, y, z);
        }
    for (int k = 0; k < nh + n; k++) {                                     /* 2: smooth + level, no cutoff */
        float x, y, sl;
        if (k < nh) { x = hi[k].x; y = hi[k].y; }
        else { if (c[k - nh].tool != VS_SUCTION) continue; x = c[k - nh].x; y = c[k - nh].y; }
        float mw = R + 0.005f;                                             /* cup rim clear of the wall */
        if (x < f->tx0 + mw || x > f->tx1 - mw || y < f->ty0 + mw || y > f->ty1 - mw) continue;
        float h = vs_z(f, x, y);
        if (h - f->zfloor < 0.012f) continue;
        float r = disc_rough(f, x, y, R, &sl);
        if (sl > 25.f) continue;
        nt = put(top, nt, NK, x, y, -1.0f * r - 0.05f * sl - 25.f * (zmax - h));
    }
    float fs[NK];
    for (int k = 0; k < nt; k++) {                                         /* 3: mid-bag, inside the face */
        float e = vs_edge_dist(f, top[k].x, top[k].y), cx, cy, off = 0.f;
        float w0 = vs_width(f, top[k].x, top[k].y, 0.f, 0.010f, &cx, &cy);
        off += w0 > 0 ? fabsf(cx - top[k].x) : 0.05f;
        float w1 = vs_width(f, top[k].x, top[k].y, 1.5708f, 0.010f, &cx, &cy);
        off += w1 > 0 ? fabsf(cy - top[k].y) : 0.05f;
        float s = top[k].s + 20.f * fminf(e, 0.05f) - 12.f * off;
        if (e < R + 0.004f) s -= 2.f;
        fs[k] = s;
    }
    /* up to 6 tries, alternating the net's best spot and ours, each on a different part of the pile */
    int usedc[VS_MAX_CANDS] = {0};
    for (int a = 0; a < VS_MAX_ATTEMPTS; a++) {
        float bx = 0, by = 0; int got = 0;
        for (int side = 0; side < 2 && !got; side++) {
            int mine = ((a + side) & 1);
            int best = -1; float bs = -1e9f;
            int lim = mine ? nt : n;
            for (int k = 0; k < lim; k++) {
                float x, y, s;
                if (mine) { if (fs[k] <= -1e8f) continue; x = top[k].x; y = top[k].y; s = fs[k]; }
                else { if (usedc[k] || c[k].tool != VS_SUCTION) continue; x = c[k].x; y = c[k].y; s = c[k].score; }
                int near = 0;
                for (int q = 0; q < out->n; q++)
                    if (hypotf(out->a[q].x - x, out->a[q].y - y) < 0.045f) near = 1;
                if (near) continue;
                if (s > bs) { bs = s; best = k; }
            }
            if (best < 0) continue;
            if (mine) { bx = top[best].x; by = top[best].y; fs[best] = -1e9f; }
            else { bx = c[best].x; by = c[best].y; usedc[best] = 1; }
            got = 1;
        }
        if (!got) break;
        out->a[out->n].x = bx; out->a[out->n].y = by; out->n++;
    }
    if (out->n == 0) {                                                     /* fallback: net's best spot */
        int best = -1;
        for (int i = 0; i < n; i++)
            if (c[i].tool == VS_SUCTION && (best < 0 || c[i].score > c[best].score)) best = i;
        if (best >= 0) { out->a[0].x = c[best].x; out->a[0].y = c[best].y; }
        else { float z; vs_highest(f, &out->a[0].x, &out->a[0].y, &z); }
        out->n = 1;
    }
    for (int a = 0; a < out->n; a++) {
        vr_attempt_t *t = &out->a[a];
        if (t->x < f->tx0 + 0.005f) t->x = f->tx0 + 0.005f;
        if (t->x > f->tx1 - 0.005f) t->x = f->tx1 - 0.005f;
        if (t->y < f->ty0 + 0.005f) t->y = f->ty0 + 0.005f;
        if (t->y > f->ty1 - 0.005f) t->y = f->ty1 - 0.005f;
        float z = vs_cup_z(f, t->x, t->y);
        if (!(z >= f->zfloor)) z = f->zfloor;
        if (z > f->zfloor + 0.29f) z = f->zfloor + 0.29f;
        t->tool = own ? VS_TOOL3 : VS_SUCTION; t->nudge_first = 0; t->dwell_ms = 800;
        t->z = z; t->yaw = 0; t->open = 0; t->approach_speed = 0.15f; t->press_mm = 6.f;
    }
    const char *msg = own ? "small bellows cup, smooth mid-bag top spot" : "cup on smooth top bag, mid-bag";
    for (int i = 0; msg[i] && i < 63; i++) { out->note[i] = msg[i]; out->note[i + 1] = 0; }
    return out->n;
}
