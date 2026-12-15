/* flat_plate_v2 -steel blanks 150x90x4 mm, 0.42 kg, lying flat, 2-4 per tote.
 * A plate is only 4 mm above the floor or the plate below it, under the cell's 6 mm edge step, so the built-in
 * often sees no surface at all. Here: 3x3-smoothed heights, keep the TOP layer (within 2 mm of the highest
 * smoothed point), chessboard distance transform, cup at the deepest interior point = plate centre (centre of
 * mass under the cup, whole cup on one plate). Second try on another plate of the same layer, then built-ins.
 */
#include "../../../common/verra_skill.h"
#include <math.h>
#include <string.h>

#define MAXPX 160000

static float sm3(const vr_frame_t *f, int i, int j)
{
    float s = 0; int n = 0;
    for (int b = j - 1; b <= j + 1; b++)
        for (int a = i - 1; a <= i + 1; a++) {
            if (a < 0 || b < 0 || a >= f->w || b >= f->h) continue;
            float v = f->z[b * f->w + a];
            if (v == v) { s += v; n++; }
        }
    return n ? s / n : -1e9f;
}

static void put(vr_plan_t *out, const vr_frame_t *f, float x, float y, float press)
{
    vr_attempt_t *a = &out->a[out->n++];
    float z = vs_cup_z(f, x, y);
    if (z < f->zfloor) z = f->zfloor;
    if (z > f->zfloor + 0.29f) z = f->zfloor + 0.29f;
    a->tool = VS_SUCTION; a->nudge_first = 0; a->dwell_ms = 500;
    a->x = x; a->y = y; a->z = z; a->yaw = 0; a->open = 0;
    a->approach_speed = 0.15f; a->press_mm = press;
}

static int inside(const vr_frame_t *f, float x, float y, float m)
{
    return x > f->tx0 + m && x < f->tx1 - m && y > f->ty0 + m && y < f->ty1 - m;
}

/* deepest point of d[] (optionally away from (ex,ey)), refined to the centre of its ridge */
static int deepest(const vr_frame_t *f, const uint8_t *d, float ex, float ey, float *px, float *py)
{
    int W = f->w, H = f->h, bi = -1, bd = 6;
    for (int j = 0; j < H; j++)
        for (int i = 0; i < W; i++) {
            int k = j * W + i;
            if (d[k] <= bd) continue;
            float x = f->x0 + (i + 0.5f) * f->res, y = f->y0 + (j + 0.5f) * f->res;
            if (!inside(f, x, y, 0.025f)) continue;
            if (ex > -1e8f && hypotf(x - ex, y - ey) < 0.06f) continue;
            bd = d[k]; bi = k;
        }
    if (bi < 0) return 0;
    float cx = f->x0 + (bi % W + 0.5f) * f->res, cy = f->y0 + (bi / W + 0.5f) * f->res;
    for (int it = 0; it < 4; it++) {               /* centre along the ridge (long axis of the plate) */
        float sx = 0, sy = 0; int n = 0;
        for (int j = 0; j < H; j++)
            for (int i = 0; i < W; i++) {
                if (d[j * W + i] + 1 < bd) continue;
                float x = f->x0 + (i + 0.5f) * f->res, y = f->y0 + (j + 0.5f) * f->res;
                if (hypotf(x - cx, y - cy) > 0.045f || !inside(f, x, y, 0.025f)) continue;
                sx += x; sy += y; n++;
            }
        if (n) { cx = sx / n; cy = sy / n; }
    }
    *px = cx; *py = cy;
    return bd;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int ncand, vr_plan_t *out)
{
    static const char *note = "plate: top-layer centre, suction";
    uint8_t d[MAXPX];
    int W = f->w, H = f->h;
    out->n = 0;
    if (W > 0 && H > 0 && W * H <= MAXPX) {
        float top = -1e9f;
        for (int j = 1; j < H - 1; j++)
            for (int i = 1; i < W - 1; i++) {
                float x = f->x0 + (i + 0.5f) * f->res, y = f->y0 + (j + 0.5f) * f->res;
                if (!inside(f, x, y, 0.01f)) continue;
                float s = sm3(f, i, j);
                if (s > top) top = s;
            }
        for (int tries = 0; tries < 3 && out->n == 0; tries++) {
            float thr = top - 0.002f - 0.004f * tries;
            for (int j = 0; j < H; j++)
                for (int i = 0; i < W; i++) {
                    float s = sm3(f, i, j);
                    d[j * W + i] = (s >= thr && i > 0 && j > 0 && i < W - 1 && j < H - 1) ? 255 : 0;
                }
            for (int j = 0; j < H; j++)            /* chessboard distance, forward */
                for (int i = 0; i < W; i++) {
                    int k = j * W + i, v = d[k];
                    if (!v) continue;
                    if (i > 0 && d[k - 1] + 1 < v) v = d[k - 1] + 1;
                    if (j > 0) {
                        if (d[k - W] + 1 < v) v = d[k - W] + 1;
                        if (i > 0 && d[k - W - 1] + 1 < v) v = d[k - W - 1] + 1;
                        if (i < W - 1 && d[k - W + 1] + 1 < v) v = d[k - W + 1] + 1;
                    }
                    d[k] = (uint8_t)v;
                }
            for (int j = H - 1; j >= 0; j--)       /* backward */
                for (int i = W - 1; i >= 0; i--) {
                    int k = j * W + i, v = d[k];
                    if (!v) continue;
                    if (i < W - 1 && d[k + 1] + 1 < v) v = d[k + 1] + 1;
                    if (j < H - 1) {
                        if (d[k + W] + 1 < v) v = d[k + W] + 1;
                        if (i < W - 1 && d[k + W + 1] + 1 < v) v = d[k + W + 1] + 1;
                        if (i > 0 && d[k + W - 1] + 1 < v) v = d[k + W - 1] + 1;
                    }
                    d[k] = (uint8_t)v;
                }
            float x1, y1, x2, y2;
            if (deepest(f, d, -1e9f, -1e9f, &x1, &y1)) {
                if (deepest(f, d, x1, y1, &x2, &y2)) {
                    /* a seam between two touching plates looks flat in d[]: try the cleaner cup seat first */
                    float b1 = vs_rough_mm(f, x1, y1) + 0.2f * vs_slope_deg(f, x1, y1);
                    float b2 = vs_rough_mm(f, x2, y2) + 0.2f * vs_slope_deg(f, x2, y2);
                    if (b2 + 1.0f < b1) { float t = x1; x1 = x2; x2 = t; t = y1; y1 = y2; y2 = t; }
                    put(out, f, x1, y1, 8.f);
                    put(out, f, x2, y2, 8.f);
                } else {
                    put(out, f, x1, y1, 8.f);
                    put(out, f, x1, y1, 12.f);     /* same plate, harder press */
                }
            }
        }
    }
    /* built-in suction candidates as backup, best score first */
    int used[VS_MAX_CANDS] = {0};
    while (out->n < 4) {
        int b = -1;
        for (int i = 0; i < ncand && i < VS_MAX_CANDS; i++)
            if (!used[i] && c[i].tool == VS_SUCTION && inside(f, c[i].x, c[i].y, 0.02f) &&
                (b < 0 || c[i].score > c[b].score)) b = i;
        if (b < 0) break;
        used[b] = 1;
        put(out, f, c[b].x, c[b].y, 6.f);
    }
    if (out->n == 0) {                              /* nothing found: stir and re-plan */
        float x, y, z; vs_highest(f, &x, &y, &z);
        if (!inside(f, x, y, 0.02f)) { x = 0.5f * (f->tx0 + f->tx1); y = 0.5f * (f->ty0 + f->ty1); }
        put(out, f, x, y, 6.f);
        out->a[0].nudge_first = (f->pass == 0);
    }
    strncpy(out->note, note, 63); out->note[63] = 0;
    return out->n;
}
