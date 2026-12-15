/* parts_bag_v1 - fingers only. A porous, wrinkled bag never seals under an 18 mm cup and its weight (the parts)
 * sits at one end, so suction misses. Find the high lumps of the pile (the parts end of the top bags), measure
 * the item across each lump at several yaws, close across the narrowest direction that fits the jaw, with room
 * for both fingers down beside it. Highest, narrowest first; spread the tries; nudge if nothing fits. */
#include "../common/verra_skill.h"
#include <math.h>
#include <string.h>

#define BS 12                       /* block size, px, for peak search */
#define MAXB 400
#define NPK 8
#define NYAW 12

typedef struct { float x, y, z, yaw, open, s; } g_t;

static float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    float bz[MAXB], bx[MAXB], by[MAXB];
    int nbx = (f->w + BS - 1) / BS, nby = (f->h + BS - 1) / BS, nb = 0;
    memset(out, 0, sizeof(*out));
    if (nbx * nby > MAXB || f->w <= 0 || f->h <= 0) return 0;
    for (int by_ = 0; by_ < nby; by_++)
        for (int bx_ = 0; bx_ < nbx; bx_++) {
            float m = -1e9f; int mi = 0, mj = 0;
            for (int j = by_ * BS; j < by_ * BS + BS && j < f->h; j += 2)
                for (int i = bx_ * BS; i < bx_ * BS + BS && i < f->w; i += 2) {
                    float v = f->z[j * f->w + i];
                    if (v == v && v > m) { m = v; mi = i; mj = j; }
                }
            bz[nb] = m; bx[nb] = f->x0 + (mi + 0.5f) * f->res; by[nb] = f->y0 + (mj + 0.5f) * f->res; nb++;
        }
    float mx = 0.02f;                                   /* keep away from the tote walls */
    g_t g[NPK * 2]; int ng = 0;
    float px[NPK], py[NPK]; int np = 0;
    for (int k = 0; k < NPK; k++) {                     /* peaks, at least 50 mm apart */
        int best = -1; float bv = f->zfloor + 0.012f;
        for (int b = 0; b < nb; b++) {
            if (bz[b] <= bv) continue;
            if (bx[b] < f->tx0 + mx || bx[b] > f->tx1 - mx || by[b] < f->ty0 + mx || by[b] > f->ty1 - mx) continue;
            int near = 0;
            for (int q = 0; q < np; q++) if (hypotf(bx[b] - px[q], by[b] - py[q]) < 0.05f) near = 1;
            if (!near) { bv = bz[b]; best = b; }
        }
        if (best < 0) break;
        px[np] = bx[best]; py[np] = by[best]; np++;
        float ztop = bz[best];
        int got = 0;
        for (int t = 0; t < NYAW && got < 2; t++) {     /* narrowest fitting yaws first */
            int bt = -1; float bw = 1e9f, bcx = 0, bcy = 0;
            for (int y = 0; y < NYAW; y++) {
                float yaw = 3.14159265f * y / NYAW, cx, cy;
                int skip = 0;
                for (int q = ng - got; q < ng; q++) {
                    float d = fabsf(g[q].yaw - yaw); if (d > 1.5708f) d = 3.14159265f - d;
                    if (d < 0.5f) skip = 1;
                }
                if (skip) continue;
                float w = vs_width(f, px[np - 1], py[np - 1], yaw, 0, &cx, &cy);
                if (w <= 0.01f || w > 0.104f) continue;
                if (w < bw) { bw = w; bt = y; bcx = cx; bcy = cy; }
            }
            if (bt < 0) break;
            float yaw = 3.14159265f * bt / NYAW, open = clampf(bw + 0.022f, 0.04f, VS_F_MAXOPEN);
            float d = open * 0.5f + VS_F_T * 0.5f, ux = cosf(yaw), uy = sinf(yaw);
            float f1 = vs_finger_floor(f, bcx + ux * d, bcy + uy * d, yaw);
            float f2 = vs_finger_floor(f, bcx - ux * d, bcy - uy * d, yaw);
            float zs = (f1 > f2 ? f1 : f2) + 0.004f;
            float zt = vs_z(f, bcx, bcy); if (zt < ztop - 0.03f) zt = ztop;
            float z = zt - 0.035f; if (z < zs) z = zs;
            if (z < f->zfloor + 0.004f) z = f->zfloor + 0.004f;
            if (zt - z < 0.012f) { /* no room beside it at this yaw: mark and try next */
                g[ng] = (g_t){bcx, bcy, z, yaw, open, -1e9f}; ng++; got++; continue;
            }
            g[ng] = (g_t){bcx, bcy, z, yaw, open, 10.f * (ztop - f->zfloor) + 3.f * (0.11f - open) - 0.3f * got};
            ng++; got++;
        }
    }
    int used[NPK * 2] = {0};
    for (int k = 0; k < VS_MAX_ATTEMPTS; k++) {
        int best = -1; float bs = -1e8f;
        for (int i = 0; i < ng; i++) {
            if (used[i] || g[i].s < -1e8f) continue;
            float s = g[i].s;
            for (int q = 0; q < out->n; q++)
                if (hypotf(out->a[q].x - g[i].x, out->a[q].y - g[i].y) < 0.03f) s -= 0.5f;
            if (s > bs) { bs = s; best = i; }
        }
        if (best < 0) break;
        used[best] = 1;
        vr_attempt_t *a = &out->a[out->n++];
        a->tool = VS_FINGERS; a->dwell_ms = 500; a->approach_speed = 0.25f;
        a->x = clampf(g[best].x, f->tx0 + 0.005f, f->tx1 - 0.005f);
        a->y = clampf(g[best].y, f->ty0 + 0.005f, f->ty1 - 0.005f);
        a->z = clampf(g[best].z, f->zfloor + 0.002f, f->zfloor + 0.29f);
        a->yaw = g[best].yaw; a->open = g[best].open;
    }
    for (int i = 0; i < n && out->n < VS_MAX_ATTEMPTS && out->n < 4; i++) {   /* built-in finger pairs as backup */
        if (c[i].tool != VS_FINGERS) continue;
        int near = 0;
        for (int q = 0; q < out->n; q++) if (hypotf(out->a[q].x - c[i].x, out->a[q].y - c[i].y) < 0.03f) near = 1;
        if (near) continue;
        vr_attempt_t *a = &out->a[out->n++];
        a->tool = VS_FINGERS; a->dwell_ms = 500; a->approach_speed = 0.25f;
        a->x = clampf(c[i].x, f->tx0 + 0.005f, f->tx1 - 0.005f);
        a->y = clampf(c[i].y, f->ty0 + 0.005f, f->ty1 - 0.005f);
        a->z = clampf(c[i].z, f->zfloor + 0.002f, f->zfloor + 0.29f);
        a->yaw = c[i].yaw; a->open = clampf(c[i].open, 0.02f, VS_F_MAXOPEN);
    }
    if (out->n == 0) {
        float x, y, z; vs_highest(f, &x, &y, &z);
        vr_attempt_t *a = &out->a[out->n++];
        a->tool = VS_FINGERS; a->nudge_first = f->pass == 0; a->dwell_ms = 500; a->approach_speed = 0.25f;
        a->x = clampf(x, f->tx0 + 0.005f, f->tx1 - 0.005f); a->y = clampf(y, f->ty0 + 0.005f, f->ty1 - 0.005f);
        a->z = clampf(z - 0.03f, f->zfloor + 0.002f, f->zfloor + 0.29f); a->yaw = 0; a->open = 0.10f;
    }
    strcpy(out->note, "fingers across the parts lump");
    return out->n;
}
