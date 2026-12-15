/* parts_bag_v1 - bag of loose parts (180x130x<=50 mm, 0.65 of 0.90 kg of parts collected at one end).
 * The bag is porous: the cup rarely seals, and when it does it is usually far from the heavy end. Use the
 * fingers: find the top of each lump (the parts end is the thick end of a bag), measure the bag across it
 * in 8 directions, close across the short side (the jaw line then passes over the parts = centre of mass),
 * wide open, tips as deep as the free space beside the bag allows. Highest lumps first, different bags.
 * Nothing fits: built-in finger pairs opened wide; still nothing: nudge and plan again.
 */
#include "../common/verra_skill.h"
#include <math.h>

#define GS 0.015f   /* seed grid step, m */
#define GX 48
#define GY 40
#define NSEED 14

static float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }

static void put(const vr_frame_t *f, vr_plan_t *out, float x, float y, float z, float yaw, float open, int nudge)
{
    vr_attempt_t *a = &out->a[out->n++];
    a->tool = VS_FINGERS; a->nudge_first = (uint8_t)nudge; a->dwell_ms = 600;
    a->x = clampf(x, f->tx0 + 0.002f, f->tx1 - 0.002f);
    a->y = clampf(y, f->ty0 + 0.002f, f->ty1 - 0.002f);
    a->z = clampf(z, f->zfloor + 0.002f, f->zfloor + 0.29f);
    a->yaw = yaw; a->open = clampf(open, 0.02f, VS_F_MAXOPEN);
    a->approach_speed = 0.25f; a->press_mm = 0;
}

static int near_any(const vr_plan_t *out, float x, float y, float d)
{
    for (int q = 0; q < out->n; q++)
        if (hypotf(out->a[q].x - x, out->a[q].y - y) < d) return 1;
    return 0;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    float g[GY][GX];
    int nx = (int)((f->tx1 - f->tx0) / GS), ny = (int)((f->ty1 - f->ty0) / GS);
    if (nx > GX) nx = GX;
    if (ny > GY) ny = GY;
    if (nx < 1) nx = 1;
    if (ny < 1) ny = 1;
    out->n = 0; out->note[0] = 0;
    for (int j = 0; j < ny; j++)
        for (int i = 0; i < nx; i++)
            g[j][i] = vs_z(f, f->tx0 + (i + 0.5f) * GS, f->ty0 + (j + 0.5f) * GS);

    /* seeds: local maxima (+-2 cells = +-30 mm) clearly above the floor, highest first */
    float sx[NSEED], sy[NSEED], sz[NSEED]; int ns = 0;
    for (int j = 0; j < ny; j++)
        for (int i = 0; i < nx; i++) {
            float z = g[j][i];
            if (z < f->zfloor + 0.012f) continue;
            int mx = 1;
            for (int b = -2; b <= 2 && mx; b++)
                for (int a = -2; a <= 2; a++) {
                    int ii = i + a, jj = j + b;
                    if ((a || b) && ii >= 0 && jj >= 0 && ii < nx && jj < ny &&
                        (g[jj][ii] > z || (g[jj][ii] == z && (b < 0 || (b == 0 && a < 0))))) { mx = 0; break; }
                }
            if (!mx) continue;
            int k;
            if (ns < NSEED) k = ns++;
            else if (z <= sz[NSEED - 1]) continue;
            else k = NSEED - 1;
            sx[k] = f->tx0 + (i + 0.5f) * GS; sy[k] = f->ty0 + (j + 0.5f) * GS; sz[k] = z;
            for (int q = k; q > 0 && sz[q] > sz[q - 1]; q--) {   /* keep sorted, highest first */
                float t;
                t = sx[q]; sx[q] = sx[q - 1]; sx[q - 1] = t;
                t = sy[q]; sy[q] = sy[q - 1]; sy[q - 1] = t;
                t = sz[q]; sz[q] = sz[q - 1]; sz[q - 1] = t;
            }
        }

    /* per seed: best jaw over 8 directions */
    float bx[NSEED], by[NSEED], bz[NSEED], byaw[NSEED], bop[NSEED], bs[NSEED]; int nb = 0;
    for (int s = 0; s < ns; s++) {
        float best = -1e9f, ex = 0, ey = 0, ez = 0, eyaw = 0, eop = 0;
        for (int k = 0; k < 8; k++) {
            float yaw = k * 0.39269908f, cx, cy;
            float w = vs_width(f, sx[s], sy[s], yaw, 0.015f, &cx, &cy);
            if (w < 0.05f || w > 0.115f) continue;
            float ztop = vs_z(f, cx, cy);
            if (ztop < sz[s] - 0.02f) continue;                     /* midpoint fell off the lump */
            float open = VS_F_MAXOPEN, h = open * 0.5f + VS_F_T * 0.5f;
            float ux = cosf(yaw), uy = sinf(yaw);
            float f1 = vs_finger_floor(f, cx + ux * h, cy + uy * h, yaw);
            float f2 = vs_finger_floor(f, cx - ux * h, cy - uy * h, yaw);
            float ff = f1 > f2 ? f1 : f2;
            float z = ztop - 0.035f;
            if (z < ff + 0.004f) z = ff + 0.004f;
            if (z < f->zfloor + 0.003f) z = f->zfloor + 0.003f;
            float depth = ztop - z;
            if (depth < 0.015f) continue;                           /* no room beside the bag */
            float sc = 2.f * (ztop - f->zfloor) + 0.8f * fminf(depth, 0.035f) - 0.5f * fabsf(w - 0.085f);
            if (sc > best) { best = sc; ex = cx; ey = cy; ez = z; eyaw = yaw; eop = open; }
        }
        if (best > -1e8f) { bx[nb] = ex; by[nb] = ey; bz[nb] = ez; byaw[nb] = eyaw; bop[nb] = eop; bs[nb] = best; nb++; }
    }
    for (int k = 0; k < 4 && nb > 0; k++) {
        int bi = -1; float bv = -1e9f;
        for (int i = 0; i < nb; i++) {
            if (bs[i] < -1e8f || near_any(out, bx[i], by[i], 0.07f)) continue;
            if (bs[i] > bv) { bv = bs[i]; bi = i; }
        }
        if (bi < 0) break;
        put(f, out, bx[bi], by[bi], bz[bi], byaw[bi], bop[bi], 0);
        bs[bi] = -1e9f;
    }
    /* built-in finger pairs, wide open */
    for (int k = 0; k < 2 && out->n < 5; k++) {
        int bi = -1; float bv = -1e9f;
        for (int i = 0; i < n && i < VS_MAX_CANDS; i++) {
            if (c[i].tool != VS_FINGERS || c[i].open < 0.07f || near_any(out, c[i].x, c[i].y, 0.05f)) continue;
            float v = c[i].score + 2.f * (c[i].z - f->zfloor);
            if (v > bv) { bv = v; bi = i; }
        }
        if (bi < 0) break;
        put(f, out, c[bi].x, c[bi].y, c[bi].z, c[bi].yaw, VS_F_MAXOPEN, 0);
    }
    if (out->n == 0 || (f->pass == 0 && out->n < VS_MAX_ATTEMPTS && out->n < 3)) {
        float x, y, z; vs_highest(f, &x, &y, &z);
        put(f, out, x, y, z - 0.03f, 0.f, VS_F_MAXOPEN, f->pass == 0);
    }
    const char *m = "fingers wide across the heavy end";
    for (int i = 0; m[i] && i < 63; i++) { out->note[i] = m[i]; out->note[i + 1] = 0; }
    return out->n;
}
