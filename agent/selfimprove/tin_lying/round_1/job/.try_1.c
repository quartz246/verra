/* tin_lying_v1 - paint tin (110 mm dia x 160 mm, 1.6 kg) lying on its side.
 * The cup (r 18 mm) only seals on the crest line of the cylinder (sag ~3 mm there, tilt grows fast off it),
 * and the tin is heavy: the cup must sit at the middle of the tin's length. For each seed (built-in
 * candidates, highest point): find the across-axis direction (shortest drop-off), centre across it (crest),
 * walk along the axis to both ends and take the middle (or 80 mm in from an end if two tins sit end to end),
 * centre across again. Highest tins first, one attempt per tin, built-in candidates as a fallback.
 */
#include "verra_skill.h"
#include <math.h>
#include <string.h>

/* distance from (x,y) along (c,s) until the height drops by `drop` below z0 (max 0.25 m) */
static float ext(const vr_frame_t *f, float x, float y, float c, float s, float z0, float drop)
{
    float d = 0.f;
    while (d < 0.25f) {
        float nx = x + c * (d + 0.003f), ny = y + s * (d + 0.003f);
        if (nx < f->tx0 || nx > f->tx1 || ny < f->ty0 || ny > f->ty1) break;
        if (vs_z(f, nx, ny) < z0 - drop) break;
        d += 0.003f;
    }
    return d;
}

/* centre (x,y) across the tin; returns the across yaw */
static float across(const vr_frame_t *f, float *x, float *y)
{
    float z0 = vs_z(f, *x, *y), bw = 1e9f, by = 0.f, bp = 0.f, bm = 0.f;
    for (int k = 0; k < 18; k++) {
        float yw = k * 3.14159265f / 18.f, c = cosf(yw), s = sinf(yw);
        float p = ext(f, *x, *y, c, s, z0, 0.015f), m = ext(f, *x, *y, -c, -s, z0, 0.015f);
        if (p + m < bw) { bw = p + m; by = yw; bp = p; bm = m; }
    }
    *x += cosf(by) * (bp - bm) * 0.5f; *y += sinf(by) * (bp - bm) * 0.5f;
    return by;
}

static int refine(const vr_frame_t *f, float *x, float *y, float *len)
{
    float yw = across(f, x, y);
    yw = across(f, x, y);
    float c = -sinf(yw), s = cosf(yw), z0 = vs_z(f, *x, *y);   /* axis direction */
    float p = ext(f, *x, *y, c, s, z0, 0.025f), m = ext(f, *x, *y, -c, -s, z0, 0.025f);
    float L = p + m, sh;
    if (L < 0.20f) sh = (p - m) * 0.5f;
    else if (p < m) sh = p - 0.08f;          /* end to end: 80 mm in from the nearer end */
    else sh = -(m - 0.08f);
    *x += c * sh; *y += s * sh;
    across(f, x, y);
    *len = L;
    return z0 - f->zfloor > 0.05f;            /* something tin-high */
}

static void put(vr_plan_t *o, const vr_frame_t *f, float x, float y)
{
    const float mg = 0.004f;
    if (x < f->tx0 + mg) x = f->tx0 + mg;
    if (x > f->tx1 - mg) x = f->tx1 - mg;
    if (y < f->ty0 + mg) y = f->ty0 + mg;
    if (y > f->ty1 - mg) y = f->ty1 - mg;
    float z = vs_cup_z(f, x, y);
    if (z < f->zfloor + 0.001f) z = f->zfloor + 0.001f;
    if (z > f->zfloor + 0.29f) z = f->zfloor + 0.29f;
    vr_attempt_t *a = &o->a[o->n++];
    memset(a, 0, sizeof *a);
    a->tool = VS_SUCTION; a->dwell_ms = 700; a->x = x; a->y = y; a->z = z;
    a->approach_speed = 0.15f; a->press_mm = 10.f;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    float sx[16], sy[16], px[16], py[16], ps[16];
    int ns = 0, np = 0;
    float hx, hy, hz; vs_highest(f, &hx, &hy, &hz);
    sx[ns] = hx; sy[ns++] = hy;
    int used[VS_MAX_CANDS] = {0};
    if (n > VS_MAX_CANDS) n = VS_MAX_CANDS;
    while (ns < 12) {                          /* seeds: highest candidates first */
        int b = -1;
        for (int i = 0; i < n; i++)
            if (!used[i] && (b < 0 || c[i].z > c[b].z)) b = i;
        if (b < 0) break;
        used[b] = 1; sx[ns] = c[b].x; sy[ns++] = c[b].y;
    }
    for (int k = 0; k < ns && np < 16; k++) {
        float x = sx[k], y = sy[k], L;
        if (!refine(f, &x, &y, &L)) continue;
        int dup = 0;
        for (int q = 0; q < np; q++) if (hypotf(px[q] - x, py[q] - y) < 0.04f) dup = 1;
        if (dup) continue;
        float sl = vs_slope_deg(f, x, y), r = vs_rough_mm(f, x, y);
        float s = 10.f * (vs_z(f, x, y) - f->zfloor) - 0.03f * sl - 0.05f * (r > 4.f ? r - 4.f : 0.f);
        if (L < 0.12f) s -= 0.3f;               /* not a whole tin seen along the axis */
        px[np] = x; py[np] = y; ps[np++] = s;
    }
    out->n = 0;
    while (out->n < 4) {
        int b = -1;
        for (int q = 0; q < np; q++) if (ps[q] > -1e8f && (b < 0 || ps[q] > ps[b])) b = q;
        if (b < 0) break;
        put(out, f, px[b], py[b]); ps[b] = -1e9f;
    }
    for (int i = 0; i < n && out->n < VS_MAX_ATTEMPTS; i++) {   /* fallback: built-in suction picks */
        if (c[i].tool != VS_SUCTION) continue;
        int dup = 0;
        for (int q = 0; q < out->n; q++) if (hypotf(out->a[q].x - c[i].x, out->a[q].y - c[i].y) < 0.03f) dup = 1;
        if (!dup) put(out, f, c[i].x, c[i].y);
    }
    if (out->n == 0) { put(out, f, hx, hy); out->a[0].nudge_first = f->pass == 0; }
    strncpy(out->note, "cup on crest, mid-length", 63);
    return out->n;
}
