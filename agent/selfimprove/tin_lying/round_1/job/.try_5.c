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
    a->tool = VS_SUCTION; a->dwell_ms = 900; a->x = x; a->y = y; a->z = z;
    a->approach_speed = 0.2f; a->press_mm = 6.f;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    int used[VS_MAX_CANDS] = {0};
    if (n > VS_MAX_CANDS) n = VS_MAX_CANDS;
    out->n = 0;
    int ms = f->pass ? 4 : 2;
    while (out->n < ms) {                      /* built-in suction picks in its own order (net score) */
        int b = -1;
        for (int i = 0; i < n; i++)
            if (!used[i] && c[i].tool == VS_SUCTION && (b < 0 || c[i].score > c[b].score)) b = i;
        if (b < 0) break;
        used[b] = 1;
        float x = c[b].x, y = c[b].y, L;
        if (refine(f, &x, &y, &L) && hypotf(x - c[b].x, y - c[b].y) < 0.035f) ; /* small fix: take it */
        else { x = c[b].x; y = c[b].y; }
        int dup = vs_slope_deg(f, x, y) > 25.f || vs_rough_mm(f, x, y) > 5.f;   /* cup cannot seal */
        for (int q = 0; q < out->n; q++) if (hypotf(out->a[q].x - x, out->a[q].y - y) < 0.05f) dup = 1;
        if (!dup) put(out, f, x, y);
    }
    int bf = -1;                               /* rescue 1: the built-in's best finger grasp */
    for (int i = 0; i < n; i++)
        if (c[i].tool == VS_FINGERS && (bf < 0 || c[i].score > c[bf].score)) bf = i;
    if (bf >= 0) {                             /* both tips and the height must pass the fence */
        float h = 0.5f * (c[bf].open > VS_F_MAXOPEN ? VS_F_MAXOPEN : c[bf].open) + VS_F_T + 0.01f;
        float dx = cosf(c[bf].yaw) * h, dy = sinf(c[bf].yaw) * h;
        for (int sg = -1; sg <= 1; sg += 2) {
            float x = c[bf].x + sg * dx, y = c[bf].y + sg * dy;
            if (x < f->tx0 || x > f->tx1 || y < f->ty0 || y > f->ty1) bf = -1;
            if (bf < 0) break;
        }
        if (bf >= 0 && (c[bf].z < f->zfloor + 0.005f || c[bf].z > f->zfloor + 0.28f)) bf = -1;
    }
    if (bf >= 0 && (f->pass == 1 || out->n < 2)) {
        vr_attempt_t *a = &out->a[out->n++];
        memset(a, 0, sizeof *a);
        a->tool = VS_FINGERS; a->dwell_ms = 500; a->x = c[bf].x; a->y = c[bf].y; a->z = c[bf].z;
        a->yaw = c[bf].yaw; a->open = c[bf].open > VS_F_MAXOPEN ? VS_F_MAXOPEN : c[bf].open;
        a->approach_speed = 0.3f;
    }
    for (int i = 0; f->pass == 1 && i < n && out->n < VS_MAX_ATTEMPTS; i++) {  /* last resort */
        if (c[i].tool != VS_SUCTION) continue;
        int dup = 0;
        for (int q = 0; q < out->n; q++) if (hypotf(out->a[q].x - c[i].x, out->a[q].y - c[i].y) < 0.05f) dup = 1;
        if (!dup) put(out, f, c[i].x, c[i].y);
    }
    if (f->pass == 0 || out->n == 0) {         /* rescue 2: stir the tote, re-plan */
        float hx, hy, hz; vs_highest(f, &hx, &hy, &hz);
        float x = hx, y = hy, L;
        refine(f, &x, &y, &L);
        put(out, f, x, y); out->a[out->n - 1].nudge_first = f->pass == 0;
    }
    strncpy(out->note, "net pick snapped to crest/mid", 63);
    return out->n;
}
