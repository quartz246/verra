/* gear shaft v1: 44 mm x 250 mm steel cylinder, 0.95 kg, lying loose.
 * A 36 mm cup on a 44 mm cylinder sees ~9 mm of curvature: suction never seals. Use the fingers, closing ACROSS
 * the shaft (yaw perpendicular to its axis) at the middle of its length (centre of mass on the jaw line), tips
 * below the shaft's equator, both fingers checked for free room. Shafts found from the height map, top first. */
#include "../common/verra_skill.h"
#include <math.h>

#define R 0.022f
#define PI 3.14159265f
typedef struct { float x, y, z, yaw, open, s, ax, ay, hl; } shaft_t;

static float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }

/* try to grip a shaft at (x,y) closing along yaw, top height h; fills z/open, returns clearance or -1 */
static float fit(const vr_frame_t *f, float x, float y, float yaw, float h, float *z, float *open)
{
    const float opens[3] = { 0.070f, 0.062f, 0.056f };
    const float dz[3] = { 0.034f, 0.030f, 0.026f };
    float c = cosf(yaw), s = sinf(yaw);
    for (int i = 0; i < 3; i++) for (int k = 0; k < 3; k++) {
        float zz = h - dz[k];
        if (zz < f->zfloor + 0.004f) zz = f->zfloor + 0.004f;
        if (zz > h - 0.024f) continue;
        float d = opens[i] * 0.5f + VS_F_T * 0.5f;
        float f1 = vs_finger_floor(f, x + c * d, y + s * d, yaw);
        float f2 = vs_finger_floor(f, x - c * d, y - s * d, yaw);
        float m = zz - (f1 > f2 ? f1 : f2);
        if (m >= 0.003f) { *z = zz; *open = opens[i]; return m; }
    }
    return -1.f;
}

static int analyse(const vr_frame_t *f, float sx, float sy, shaft_t *o)
{
    float bw = 1e9f, byaw = 0, cx = sx, cy = sy, tx, ty;
    for (int k = 0; k < 12; k++) {                          /* narrowest direction = across the shaft */
        float yaw = k * PI / 12.f, w = vs_width(f, sx, sy, yaw, 0.012f, &tx, &ty);
        if (w > 0 && w < bw) { bw = w; byaw = yaw; cx = tx; cy = ty; }
    }
    for (int k = -2; k <= 2; k++) {
        float yaw = byaw + k * PI / 48.f, w = vs_width(f, sx, sy, yaw, 0.012f, &tx, &ty);
        if (w > 0 && w < bw - 1e-4f) { bw = w; byaw = yaw; cx = tx; cy = ty; }
    }
    if (bw < 0.026f || bw > 0.056f) return 0;              /* 12 mm below the top: ~39 mm */
    float ayaw = byaw + PI * 0.5f, ax = cosf(ayaw), ay = sinf(ayaw), mx, my;
    float len = vs_width(f, cx, cy, ayaw, 0, &mx, &my);
    if (len < 0.10f) return 0;
    float h = vs_z(f, cx, cy), score = 0.f;
    if (len > 0.32f) {                                      /* two shafts end to end: take the one we are on */
        float t = (cx - mx) * ax + (cy - my) * ay, sg = t >= 0 ? 1.f : -1.f;
        float e = len * 0.5f - 0.125f;
        mx += sg * e * ax; my += sg * e * ay; len = 0.25f; score -= 0.3f;
    } else if (len < 0.20f) score -= 0.4f;                  /* one end hidden: centre uncertain */
    const float sh[5] = { 0, 0.025f, -0.025f, 0.045f, -0.045f };
    for (int i = 0; i < 5; i++) {
        float gx = mx + sh[i] * ax, gy = my + sh[i] * ay, z, op;
        if (gx < f->tx0 + 0.01f || gx > f->tx1 - 0.01f || gy < f->ty0 + 0.01f || gy > f->ty1 - 0.01f) continue;
        float gh = vs_z(f, gx, gy);
        if (fabsf(gh - h) > 0.012f) continue;               /* something lies across here */
        float m = fit(f, gx, gy, byaw, gh, &z, &op);
        if (m < 0) continue;
        o->x = gx; o->y = gy; o->z = z; o->yaw = byaw; o->open = op;
        o->ax = ax; o->ay = ay; o->hl = len * 0.5f;
        o->s = score + 4.f * (gh - f->zfloor) + 2.f * fminf(m, 0.02f) - 4.f * fabsf(sh[i]) - fabsf(bw - 0.039f) * 5.f;
        return 1;
    }
    return 0;
}

static float seg_dist(const shaft_t *s, float x, float y)
{
    float t = clampf((x - s->x) * s->ax + (y - s->y) * s->ay, -s->hl - 0.02f, s->hl + 0.02f);
    return hypotf(x - s->x - t * s->ax, y - s->y - t * s->ay);
}

static void put(vr_attempt_t *a, int tool, float x, float y, float z, float yaw, float open, int nudge)
{
    a->tool = tool; a->nudge_first = nudge; a->dwell_ms = 600; a->x = x; a->y = y; a->z = z;
    a->yaw = yaw; a->open = open; a->approach_speed = 0.25f; a->press_mm = 0;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    shaft_t sh[8]; int ns = 0, evals = 0;
    uint8_t tried[4096] = {0};
    int step = (int)(0.012f / f->res); if (step < 1) step = 1;
    int gw = f->w / step, gh = f->h / step;
    if (gw * gh > 4096) { step = (int)ceilf(sqrtf((float)f->w * f->h / 4096.f)) + 1; gw = f->w / step; gh = f->h / step; }
    out->n = 0;
    while (ns < 8 && evals < 40) {                          /* highest untried seed first */
        int bi = -1; float bz = f->zfloor + 0.030f;
        for (int j = 0; j < gh; j++) for (int i = 0; i < gw; i++) {
            if (tried[j * gw + i]) continue;
            float z = f->z[(j * step) * f->w + i * step];
            if (z > bz) { bz = z; bi = j * gw + i; }
        }
        if (bi < 0) break;
        tried[bi] = 1; evals++;
        float x = f->x0 + ((bi % gw) * step + 0.5f) * f->res, y = f->y0 + ((bi / gw) * step + 0.5f) * f->res;
        int near = 0;
        for (int q = 0; q < ns; q++) if (seg_dist(&sh[q], x, y) < 0.03f) near = 1;
        if (near) continue;
        if (analyse(f, x, y, &sh[ns])) {
            for (int q = 0; q < ns; q++) if (hypotf(sh[q].x - sh[ns].x, sh[q].y - sh[ns].y) < 0.03f) near = 1;
            if (!near) ns++;
        }
    }
    int own = f->pass == 0 ? 3 : 5;
    for (int k = 0; k < ns && out->n < own; k++) {          /* best shafts first */
        int b = -1;
        for (int q = 0; q < ns; q++) if (sh[q].s > -1e8f && (b < 0 || sh[q].s > sh[b].s)) b = q;
        if (b < 0) break;
        put(&out->a[out->n++], VS_FINGERS, sh[b].x, sh[b].y, sh[b].z, sh[b].yaw, sh[b].open, 0);
        sh[b].s = -1e9f;
    }
    const char *m = "fingers across shaft, mid-length";
    if (f->pass == 1)                                       /* after the stir: built-in finger pairs as backup */
        for (int i = 0; i < n && out->n < VS_MAX_ATTEMPTS; i++) {
            if (c[i].tool != VS_FINGERS || c[i].open < 0.045f) continue;
            put(&out->a[out->n++], VS_FINGERS, c[i].x, c[i].y, c[i].z, c[i].yaw, fminf(c[i].open, VS_F_MAXOPEN), 0);
        }
    if (f->pass == 0 || out->n == 0) {                      /* first pass: then stir and re-plan on a fresh frame */
        float x, y, z; vs_highest(f, &x, &y, &z);
        x = clampf(x, f->tx0 + 0.02f, f->tx1 - 0.02f); y = clampf(y, f->ty0 + 0.02f, f->ty1 - 0.02f);
        z = clampf(z - 0.03f, f->zfloor + 0.004f, f->zfloor + 0.29f);
        put(&out->a[out->n++], VS_FINGERS, x, y, z, 0, 0.070f, f->pass == 0);
        if (ns == 0) m = "shaft: none found, stir";
    }
    for (int i = 0; m[i] && i < 63; i++) { out->note[i] = m[i]; out->note[i + 1] = 0; }
    return out->n;
}
