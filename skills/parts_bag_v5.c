/* parts_bag v1 - suction on the heavy end.
 * A flat bag (130 x 180 mm) never fits the 110 mm finger opening, so fingers are skipped (no tool change).
 * 0.65 of 0.90 kg of parts gather at one end: that end is the thick lump, the bag's highest region, and the
 * centre of mass sits close to it. The built-in aims at the flat light end and the cup peels off.
 * Find the lumps (local height maxima), and for each put the cup on the flattest-enough spot nearest the peak,
 * pressing in a little and dwelling longer so the porous fabric settles. Highest lumps (top of the pile) first.
 */
#include "../common/verra_skill.h"
#include <math.h>
#include <string.h>

#define MAXP 8

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

static int pick_near(const vr_frame_t *f, float px, float py, float pz, float lim_s, float lim_r,
                     const float *ux, const float *uy, int nu, float *bx, float *by)
{
    float best = 1e9f; int found = 0;
    float m = VS_CUP_R + 0.004f;
    for (int a = -8; a <= 8; a++)
        for (int b = -8; b <= 8; b++) {
            float d = 0.006f * sqrtf((float)(a * a + b * b));
            if (d > 0.050f) continue;
            float x = px + 0.006f * a, y = py + 0.006f * b;
            if (x < f->tx0 + m || x > f->tx1 - m || y < f->ty0 + m || y > f->ty1 - m) continue;
            float zz = vs_z(f, x, y);
            if (pz - zz > 0.025f) continue;                     /* fell off the lump: another bag or floor */
            int dup = 0;
            for (int q = 0; q < nu; q++)
                if (hypotf(ux[q] - x, uy[q] - y) < 0.012f) dup = 1;
            if (dup) continue;
            float s = vs_slope_deg(f, x, y), r = vs_rough_mm(f, x, y);
            if (s > lim_s || r > lim_r) continue;
            float sc = d * 1000.f + 0.3f * s + 1.5f * r;
            if (sc < best) { best = sc; *bx = x; *by = y; found = 1; }
        }
    return found;
}

static void fill(const vr_frame_t *f, vr_attempt_t *a, float x, float y)
{
    memset(a, 0, sizeof *a);
    a->tool = VS_SUCTION; a->nudge_first = 0; a->dwell_ms = 900;
    a->x = clampf(x, f->tx0 + 0.005f, f->tx1 - 0.005f);
    a->y = clampf(y, f->ty0 + 0.005f, f->ty1 - 0.005f);
    a->z = clampf(vs_cup_z(f, a->x, a->y), f->zfloor + 0.001f, f->zfloor + 0.295f);
    a->yaw = 0; a->open = 0; a->approach_speed = 0.15f; a->press_mm = 8.f;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    float pxs[MAXP], pys[MAXP], pzs[MAXP]; int np = 0;
    float ux[VS_MAX_ATTEMPTS], uy[VS_MAX_ATTEMPTS];
    memset(out, 0, sizeof *out);
    /* 1. lumps: points that are the highest within 60 mm, sampled on a 6 mm grid */
    int st = (int)(0.006f / f->res); if (st < 1) st = 1;
    int rr = (int)(0.060f / f->res);
    int mg = (int)((VS_CUP_R + 0.004f) / f->res) + 1;
    for (int j = mg; j < f->h - mg; j += st)
        for (int i = mg; i < f->w - mg; i += st) {
            float h = f->z[j * f->w + i];
            if (!(h > f->zfloor + 0.012f)) continue;
            int ok = 1;
            for (int b = -rr; b <= rr && ok; b += st)
                for (int a = -rr; a <= rr; a += st) {
                    int ii = i + a, jj = j + b;
                    if (ii < 0 || jj < 0 || ii >= f->w || jj >= f->h || a * a + b * b > rr * rr) continue;
                    if (f->z[jj * f->w + ii] > h) { ok = 0; break; }
                }
            if (!ok) continue;
            float x = f->x0 + (i + 0.5f) * f->res, y = f->y0 + (j + 0.5f) * f->res;
            int dup = 0;
            for (int q = 0; q < np; q++) if (hypotf(pxs[q] - x, pys[q] - y) < 0.05f) dup = 1;
            if (dup) continue;
            int k;                                            /* insert sorted by height, drop the lowest */
            if (np < MAXP) k = np++;
            else { if (pzs[MAXP - 1] >= h) continue; k = MAXP - 1; }
            while (k > 0 && pzs[k - 1] < h) { pxs[k] = pxs[k - 1]; pys[k] = pys[k - 1]; pzs[k] = pzs[k - 1]; k--; }
            pxs[k] = x; pys[k] = y; pzs[k] = h;
        }
    /* 2. one cup spot per lump, highest lump first; then a second spot on the top lumps */
    for (int round = 0; round < 2 && out->n < VS_MAX_ATTEMPTS; round++)
        for (int p = 0; p < np && out->n < VS_MAX_ATTEMPTS; p++) {
            float bx, by;
            if (round == 1 && p >= 3) break;
            if (!pick_near(f, pxs[p], pys[p], pzs[p], 15.f, 3.0f, ux, uy, out->n, &bx, &by) &&
                !pick_near(f, pxs[p], pys[p], pzs[p], 22.f, 4.5f, ux, uy, out->n, &bx, &by)) continue;
            ux[out->n] = bx; uy[out->n] = by;
            fill(f, &out->a[out->n++], bx, by);
        }
    /* 3. nothing found: the built-in's best suction spots, in its own order */
    for (int i = 0; i < n && out->n < 2; i++) {
        if (c[i].tool != VS_SUCTION) continue;
        ux[out->n] = c[i].x; uy[out->n] = c[i].y;
        fill(f, &out->a[out->n++], c[i].x, c[i].y);
    }
    if (out->n == 0) {
        float x, y, z; vs_highest(f, &x, &y, &z);
        fill(f, &out->a[out->n++], x, y);
        if (f->pass == 0) out->a[0].nudge_first = 1;
    }
    const char *m = "cup on the heavy end (lump)";
    for (int i = 0; m[i] && i < 63; i++) { out->note[i] = m[i]; out->note[i + 1] = 0; }
    return out->n;
}
