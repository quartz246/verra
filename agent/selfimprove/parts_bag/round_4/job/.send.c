/* parts_bag_v3 - bags of loose parts: soft, porous, 0.9 kg with the weight lumped at one (thick) end.
 * Field (v2): fingers held 33/73, suction 17/228 (and ~4/150 on bags lying on the floor). Tries piled up as
 * 5 suction misses after one finger miss; the same failed finger spot was retried across nudges and lines.
 * Nudges cost no tries. So: fingers across the whole lump (v2 rule, slightly wider net), skip spots the log
 * says failed, then STIR instead of suction; suction only on raised bags, or once the stir budget is spent.
 */
#include "../../../common/verra_skill.h"
#include <math.h>

#define G 0.009f
#define MX 80
#define MY 60
#define PI 3.14159265f
#define WMIN 0.056f
#define WMAX 0.094f
#define NUDGES 3
typedef struct { float s, x, y, z, yaw, open; int tool; } opt_t;

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    static const float dep[3] = {0.022f, 0.016f, 0.030f};
    static const float drops[2] = {0.02f, 0.015f};
    float hz[MX][MY]; opt_t o[128]; int no = 0;
    if (f->pass == 0) f->state[0] = 0; else if (f->state[0] < 250) f->state[0]++;
    int nudge_ok = f->state[0] < NUDGES;
    float hx, hy, hzz; vs_highest(f, &hx, &hy, &hzz);
    int nx = (int)((f->tx1 - f->tx0 - 0.02f) / G), ny = (int)((f->ty1 - f->ty0 - 0.02f) / G);
    if (nx > MX) nx = MX;
    if (ny > MY) ny = MY;
    float ax = f->tx0 + 0.01f, ay = f->ty0 + 0.01f, zmax = f->zfloor;
    for (int i = 0; i < nx; i++) for (int j = 0; j < ny; j++) {
        hz[i][j] = vs_z(f, ax + i * G, ay + j * G); if (hz[i][j] > zmax) zmax = hz[i][j];
    }
    for (int i = 2; i < nx - 2 && no < 110; i++) for (int j = 2; j < ny - 2 && no < 110; j++) {
        float z0 = hz[i][j];
        if (z0 < f->zfloor + 0.015f) continue;
        int peak = 1;
        for (int di = -2; di <= 2 && peak; di++) for (int dj = -2; dj <= 2; dj++)
            if (hz[i + di][j + dj] > z0 + 1e-4f) { peak = 0; break; }
        if (!peak) continue;
        float x = ax + i * G, y = ay + j * G;
        float top = 0.5f + 1.5f * (z0 - f->zfloor) / (zmax - f->zfloor + 1e-3f);   /* top of pile first */
        /* fingers across the whole lump: narrowest yaw whose width is still a whole lump */
        float bw = 1, byaw = 0, bcx = x, bcy = y, bz = 0, bpen = 0;
        for (int dd = 0; dd < 2 && bw >= 1; dd++) for (int k = 0; k < 16; k++) {
            float yaw = k * PI / 16, cx, cy;
            float w = vs_width(f, x, y, yaw, drops[dd], &cx, &cy);
            if (w < WMIN || w > WMAX || w >= bw) continue;
            float zc = vs_z(f, cx, cy);
            float op = clampf(w + 0.016f, 0.03f, VS_F_MAXOPEN), r = op * 0.5f + VS_F_T * 0.5f;
            float c1 = vs_finger_floor(f, cx + r * cosf(yaw), cy + r * sinf(yaw), yaw);
            float c2 = vs_finger_floor(f, cx - r * cosf(yaw), cy - r * sinf(yaw), yaw);
            for (int d = 0; d < 3; d++) {
                float zt = zc - dep[d];
                if (zt < f->zfloor + 0.004f) zt = f->zfloor + 0.004f;
                if (c1 > zt - 0.003f || c2 > zt - 0.003f) continue;
                bw = w; byaw = yaw; bcx = cx; bcy = cy; bz = zt; bpen = dd ? 0.3f : 0; break;
            }
        }
        if (bw < 1) {
            opt_t *p = &o[no++];
            p->tool = VS_FINGERS; p->x = bcx; p->y = bcy; p->z = bz; p->yaw = byaw;
            p->open = clampf(bw + 0.016f, 0.03f, VS_F_MAXOPEN);
            p->s = 2.f + top - 8.f * fabsf(bw - 0.080f) - bpen;
        }
        /* suction backup: smoothest spot within 3 cm of the crown, raised bags only (floor bags ~3 %) */
        if (z0 < f->zfloor + 0.07f && nudge_ok) continue;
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
            p->s = 0.2f * top * bs + (z0 >= f->zfloor + 0.07f ? 0.3f : 0);
        }
    }
    /* builtin finger pairs that span a whole lump rank between ours and suction; narrow ones are dropped */
    for (int i = 0; i < n && no < 128; i++) {
        if (c[i].tool == VS_FINGERS && c[i].open < 0.072f) continue;
        if (c[i].tool == VS_SUCTION && nudge_ok && c[i].z < f->zfloor + 0.07f) continue;
        opt_t *p = &o[no++];
        p->tool = c[i].tool; p->x = c[i].x; p->y = c[i].y; p->z = c[i].z; p->yaw = c[i].yaw; p->open = c[i].open;
        p->s = (c[i].tool == VS_FINGERS ? 1.f + 2.f * (c[i].z - f->zfloor) / (zmax - f->zfloor + 1e-3f) : 0.05f)
             + 0.2f * clampf(c[i].score, 0, 1);
    }
    /* a spot that already missed (log: relative to the highest point) on an unchanged pile misses again */
    for (int i = 0; i < no; i++) for (int q = 0; q < f->nlog && q < 16; q++) {
        const vr_log_t *l = &f->log[q];
        if (l->held) continue;
        if (hypotf(o[i].x - hx - l->dx, o[i].y - hy - l->dy) < 0.025f && fabsf(o[i].z - l->z) < 0.02f) o[i].s -= 2.5f;
    }
    out->n = 0;
    int used[128] = {0}, nfing = 0;
    while (out->n < VS_MAX_ATTEMPTS) {
        int b = -1; float bsc = -1e9f;
        for (int i = 0; i < no; i++) {
            if (used[i]) continue;
            float s = o[i].s;
            for (int q = 0; q < out->n; q++)
                if (hypotf(out->a[q].x - o[i].x, out->a[q].y - o[i].y) < 0.04f) s -= 3.f;
            if (s > bsc) { bsc = s; b = i; }
        }
        if (b < 0) break;
        if (nudge_ok && bsc < 0.f) break;               /* rather stir than try a known-bad spot */
        used[b] = 1;
        vr_attempt_t *a = &out->a[out->n++];
        a->tool = (uint8_t)o[b].tool; a->nudge_first = 0;
        a->x = clampf(o[b].x, f->tx0 + 0.01f, f->tx1 - 0.01f);
        a->y = clampf(o[b].y, f->ty0 + 0.01f, f->ty1 - 0.01f);
        a->z = clampf(o[b].z, f->zfloor + 0.002f, f->zfloor + 0.29f);
        if (o[b].tool == VS_FINGERS) {
            nfing++;
            a->yaw = o[b].yaw; a->open = clampf(o[b].open, 0.02f, VS_F_MAXOPEN);
            a->dwell_ms = 600; a->approach_speed = 0.2f; a->press_mm = 0;
        } else {
            a->yaw = 0; a->open = 0; a->dwell_ms = 1200; a->approach_speed = 0.1f; a->press_mm = 10.f;
        }
    }
    /* stir when the fingers run out (it costs no tries); nothing at all to grip: stir first */
    if (nudge_ok && (out->n < VS_MAX_ATTEMPTS || nfing == 0)) {
        if (nfing == 0 && f->pass == 0) out->n = 0;
        if (out->n == VS_MAX_ATTEMPTS) out->n--;
        vr_attempt_t *a = &out->a[out->n++];
        a->tool = VS_FINGERS; a->nudge_first = 1; a->dwell_ms = 600;
        a->x = clampf(hx, f->tx0 + 0.01f, f->tx1 - 0.01f); a->y = clampf(hy, f->ty0 + 0.01f, f->ty1 - 0.01f);
        a->z = clampf(hzz - 0.02f, f->zfloor + 0.002f, f->zfloor + 0.29f);
        a->yaw = 0; a->open = 0.09f; a->approach_speed = 0.2f; a->press_mm = 0;
    }
    if (out->n == 0) {                        /* stir budget spent and nothing found: wide grab at the top */
        vr_attempt_t *a = &out->a[out->n++];
        a->tool = VS_FINGERS; a->nudge_first = 0; a->dwell_ms = 600;
        a->x = clampf(hx, f->tx0 + 0.01f, f->tx1 - 0.01f); a->y = clampf(hy, f->ty0 + 0.01f, f->ty1 - 0.01f);
        a->z = clampf(hzz - 0.02f, f->zfloor + 0.002f, f->zfloor + 0.29f);
        a->yaw = 0; a->open = 0.10f; a->approach_speed = 0.2f; a->press_mm = 0;
    }
    const char *m = "fingers across the lump, stir before suction";
    for (int i = 0; m[i] && i < 63; i++) { out->note[i] = m[i]; out->note[i + 1] = 0; }
    return out->n;
}
