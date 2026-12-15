/* parts_bag_v8 - fingers only, ACROSS the whole bag at its parts end.
 * Field data: finger grasps opened < 80 mm held 0/66; >= 80 mm held 29/86. Closing across the narrow direction of
 * the parts lump (along the bag) puts one finger on the bag's own flat tail, not outside the item, and pinches
 * cloth. Instead: at each high lump (the parts end of a top bag, i.e. near its centre of mass), measure the item
 * width at 12 yaws and close across the WIDEST direction that still fits the jaw, jaw fully open, tips low beside
 * the bag. Highest lumps first, spread the tries, nudge if nothing fits. */
#include "../common/verra_skill.h"
#include <math.h>
#include <string.h>

#define BS 12
#define MAXB 400
#define NPK 6
#define NYAW 12
#define WMIN 0.070f                 /* narrower than this = a lump or wrinkle, not the whole bag */
#define WMAX 0.098f                 /* leaves >= 6 mm each side at full open */

typedef struct { float x, y, z, yaw, s; } g_t;

static float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    float bz[MAXB], bx[MAXB], by[MAXB];
    int nbx = (f->w + BS - 1) / BS, nby = (f->h + BS - 1) / BS, nb = 0;
    (void)c; (void)n;
    memset(out, 0, sizeof(*out));
    if (f->w <= 0 || f->h <= 0 || nbx * nby > MAXB) return 0;
    for (int b2 = 0; b2 < nby; b2++)
        for (int b1 = 0; b1 < nbx; b1++) {
            float m = -1e9f; int mi = b1 * BS, mj = b2 * BS;
            for (int j = b2 * BS; j < b2 * BS + BS && j < f->h; j += 2)
                for (int i = b1 * BS; i < b1 * BS + BS && i < f->w; i += 2) {
                    float v = f->z[j * f->w + i];
                    if (v == v && v > m) { m = v; mi = i; mj = j; }
                }
            bz[nb] = m; bx[nb] = f->x0 + (mi + 0.5f) * f->res; by[nb] = f->y0 + (mj + 0.5f) * f->res; nb++;
        }
    const float mx = 0.02f, open = VS_F_MAXOPEN;
    g_t g[NPK * 2]; int ng = 0;
    float px[NPK], py[NPK]; int np = 0;
    for (int k = 0; k < NPK; k++) {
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
        float ztop = bz[best], wy[NYAW], wx[NYAW], wv[NYAW];
        for (int y = 0; y < NYAW; y++) {
            float cx, cy;
            wv[y] = vs_width(f, px[np - 1], py[np - 1], 3.14159265f * y / NYAW, 0, &cx, &cy);
            wx[y] = cx; wy[y] = cy;
        }
        int got = 0, prev = -1;
        for (int t = 0; t < 2; t++) {               /* widest fitting yaw, then the next widest far from it */
            int bt = -1; float bw = -1.f;
            for (int y = 0; y < NYAW; y++) {
                if (wv[y] < WMIN || wv[y] > WMAX || y == prev) continue;
                if (prev >= 0) { int d = y > prev ? y - prev : prev - y; if (d > NYAW / 2) d = NYAW - d; if (d < 2) continue; }
                if (wv[y] > bw) { bw = wv[y]; bt = y; }
            }
            if (bt < 0) break;
            prev = bt;
            float yaw = 3.14159265f * bt / NYAW, bcx = wx[bt], bcy = wy[bt];
            float d = open * 0.5f + VS_F_T * 0.5f, ux = cosf(yaw), uy = sinf(yaw);
            float f1 = vs_finger_floor(f, bcx + ux * d, bcy + uy * d, yaw);
            float f2 = vs_finger_floor(f, bcx - ux * d, bcy - uy * d, yaw);
            float zs = (f1 > f2 ? f1 : f2) + 0.004f;
            float zt = vs_z(f, bcx, bcy); if (zt < ztop - 0.03f) zt = ztop;
            float z = zt - 0.035f; if (z < zs) z = zs;
            if (z < f->zfloor + 0.004f) z = f->zfloor + 0.004f;
            if (zt - z < 0.012f) continue;          /* no room for the fingers beside the bag */
            g[ng++] = (g_t){bcx, bcy, z, yaw, 10.f * (ztop - f->zfloor) + 8.f * bw - 0.3f * got};
            got++;
        }
    }
    int used[NPK * 2] = {0};
    for (int k = 0; k < VS_MAX_ATTEMPTS; k++) {
        int best = -1; float bs = -1e8f;
        for (int i = 0; i < ng; i++) {
            if (used[i]) continue;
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
        a->yaw = g[best].yaw; a->open = open;
    }
    if (out->n == 0) {                              /* nothing spans the jaw: stir and look again */
        float x, y, z; vs_highest(f, &x, &y, &z);
        vr_attempt_t *a = &out->a[out->n++];
        a->tool = VS_FINGERS; a->nudge_first = f->pass == 0; a->dwell_ms = 500; a->approach_speed = 0.25f;
        a->x = clampf(x, f->tx0 + 0.005f, f->tx1 - 0.005f); a->y = clampf(y, f->ty0 + 0.005f, f->ty1 - 0.005f);
        a->z = clampf(z - 0.03f, f->zfloor + 0.002f, f->zfloor + 0.29f); a->yaw = 0; a->open = open;
    }
    strcpy(out->note, "fingers across the whole bag, wide open");
    return out->n;
}
