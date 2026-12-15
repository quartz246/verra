/* parts_bag_v1 - bags of loose parts: soft, porous, 0.9 kg with the weight lumped at one (thick) end.
 * Suction leaks on the porous cloth and the lump is too wrinkled to seal; a cup on the flat light end peels off.
 * So: find the lumps (local height maxima = the parts end of a bag, top of the pile first) and close the fingers
 * ACROSS the lump where it is narrow enough, tips below its crown, with free room on both sides. That puts the
 * centre of mass on the jaw line. Suction stays as a backup on the smoothest spot next to a lump, pressed and
 * dwelt long. Tool order follows what the cell log says is holding (per-tool hit rate with field priors).
 */
#include "../../../common/verra_skill.h"
#include <math.h>

#define G 0.009f
#define MX 80
#define MY 60
#define PI 3.14159265f
typedef struct { float s, x, y, z, yaw, open; int tool; } opt_t;

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    float hz[MX][MY]; opt_t o[96]; int no = 0;
    int nx = (int)((f->tx1 - f->tx0 - 0.02f) / G), ny = (int)((f->ty1 - f->ty0 - 0.02f) / G);
    if (nx > MX) nx = MX;
    if (ny > MY) ny = MY;
    float ax = f->tx0 + 0.01f, ay = f->ty0 + 0.01f, zmax = f->zfloor;
    for (int i = 0; i < nx; i++) for (int j = 0; j < ny; j++) {
        hz[i][j] = vs_z(f, ax + i * G, ay + j * G); if (hz[i][j] > zmax) zmax = hz[i][j];
    }
    /* per-tool hit rate from the log, field priors: fingers ~18 %, suction ~4 % */
    float hit[2] = {0.04f * 4, 0.18f * 4}, tries[2] = {4, 4};
    for (int k = 0; k < f->nlog; k++) { int t = f->log[k].tool & 1; tries[t] += 1; hit[t] += f->log[k].held; }
    float rate[2] = {hit[0] / tries[0], hit[1] / tries[1]};

    for (int i = 2; i < nx - 2 && no < 90; i++) for (int j = 2; j < ny - 2 && no < 90; j++) {
        float z0 = hz[i][j];
        if (z0 < f->zfloor + 0.015f) continue;
        int peak = 1;
        for (int di = -2; di <= 2 && peak; di++) for (int dj = -2; dj <= 2; dj++)
            if (hz[i + di][j + dj] > z0 + 1e-4f) { peak = 0; break; }
        if (!peak) continue;
        float x = ax + i * G, y = ay + j * G;
        float top = 0.5f + 1.5f * (z0 - f->zfloor) / (zmax - f->zfloor + 1e-3f);   /* top of pile first */
        /* fingers across the lump: narrowest valid yaw */
        float d1, d2, bw = 1, byaw = 0, bcx = x, bcy = y, bz = 0;
        for (int k = 0; k < 12; k++) {
            float yaw = k * PI / 12, cx, cy;
            float w = vs_width(f, x, y, yaw, 0.02f, &cx, &cy);
            if (w < 0.025f || w > 0.092f || w >= bw) continue;
            float zc = vs_z(f, cx, cy), zt = zc - 0.022f;
            if (zt < f->zfloor + 0.004f) zt = f->zfloor + 0.004f;
            float op = clampf(w + 0.016f, 0.03f, VS_F_MAXOPEN), r = op * 0.5f + VS_F_T * 0.5f;
            float c1 = vs_finger_floor(f, cx + r * cosf(yaw), cy + r * sinf(yaw), yaw);
            float c2 = vs_finger_floor(f, cx - r * cosf(yaw), cy - r * sinf(yaw), yaw);
            if (c1 > zt - 0.003f || c2 > zt - 0.003f) continue;
            /* the width across must be larger (we are across the short side of the lump) */
            float w2 = vs_width(f, x, y, yaw + PI / 2, 0.02f, &d1, &d2);
            if (w2 > 0 && w2 < w * 0.9f) continue;
            bw = w; byaw = yaw; bcx = cx; bcy = cy; bz = zt;
        }
        if (bw < 1) {
            opt_t *p = &o[no++];
            p->tool = VS_FINGERS; p->x = bcx; p->y = bcy; p->z = bz; p->yaw = byaw;
            p->open = clampf(bw + 0.016f, 0.03f, VS_F_MAXOPEN);
            p->s = rate[1] * top * (1.1f - bw * 3.f);
        }
        /* suction: smoothest spot within 3 cm of the crown */
        float bs = -1, sx = x, sy = y;
        for (int k = 0; k < 13; k++) {
            float rr = k ? (k <= 6 ? 0.015f : 0.03f) : 0, aa = k * PI / 3;
            float px = x + rr * cosf(aa), py = y + rr * sinf(aa);
            float rough = vs_rough_mm(f, px, py), sl = vs_slope_deg(f, px, py);
            if (rough > 4.f || sl > 20.f || vs_edge_dist(f, px, py) < 0.02f) continue;
            float q = 1.f - rough / 6.f - sl / 40.f - rr * 8.f;
            if (q > bs) { bs = q; sx = px; sy = py; }
        }
        if (bs > 0) {
            opt_t *p = &o[no++];
            p->tool = VS_SUCTION; p->x = sx; p->y = sy; p->z = vs_cup_z(f, sx, sy); p->yaw = 0; p->open = 0;
            p->s = rate[0] * top * bs;
        }
    }
    /* builtin finger candidates as extra options, builtin suction as last resort */
    for (int i = 0; i < n && no < 96; i++) {
        opt_t *p = &o[no++];
        p->tool = c[i].tool; p->x = c[i].x; p->y = c[i].y; p->z = c[i].z; p->yaw = c[i].yaw; p->open = c[i].open;
        p->s = (c[i].tool == VS_FINGERS ? rate[1] * 0.5f : rate[0] * 0.3f) * (0.5f + 0.5f * clampf(c[i].score, 0, 1));
    }
    out->n = 0;
    int used[96] = {0};
    while (out->n < VS_MAX_ATTEMPTS) {
        int b = -1; float bsc = -1e9f;
        for (int i = 0; i < no; i++) {
            if (used[i]) continue;
            float s = o[i].s;
            for (int q = 0; q < out->n; q++)
                if (hypotf(out->a[q].x - o[i].x, out->a[q].y - o[i].y) < 0.04f) s -= 1.f;
            if (s > bsc) { bsc = s; b = i; }
        }
        if (b < 0) break;
        used[b] = 1;
        vr_attempt_t *a = &out->a[out->n++];
        a->tool = (uint8_t)o[b].tool; a->nudge_first = 0;
        a->x = clampf(o[b].x, f->tx0 + 0.01f, f->tx1 - 0.01f);
        a->y = clampf(o[b].y, f->ty0 + 0.01f, f->ty1 - 0.01f);
        a->z = clampf(o[b].z, f->zfloor + 0.002f, f->zfloor + 0.29f);
        if (o[b].tool == VS_FINGERS) {
            a->yaw = o[b].yaw; a->open = clampf(o[b].open, 0.02f, VS_F_MAXOPEN);
            a->dwell_ms = 600; a->approach_speed = 0.2f; a->press_mm = 0;
        } else {
            a->yaw = 0; a->open = 0; a->dwell_ms = 1200; a->approach_speed = 0.1f; a->press_mm = 10.f;
        }
    }
    if (out->n == 0) {                        /* nothing at all: stir, then plan again */
        float x, y, z; vs_highest(f, &x, &y, &z);
        vr_attempt_t *a = &out->a[out->n++];
        a->tool = VS_FINGERS; a->nudge_first = 1; a->dwell_ms = 600;
        a->x = clampf(x, f->tx0 + 0.01f, f->tx1 - 0.01f); a->y = clampf(y, f->ty0 + 0.01f, f->ty1 - 0.01f);
        a->z = clampf(z - 0.02f, f->zfloor + 0.002f, f->zfloor + 0.29f);
        a->yaw = 0; a->open = 0.09f; a->approach_speed = 0.2f; a->press_mm = 0;
    }
    const char *m = "fingers across the parts lump";
    for (int i = 0; m[i] && i < 63; i++) { out->note[i] = m[i]; out->note[i + 1] = 0; }
    return out->n;
}
