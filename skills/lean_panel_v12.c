/* lean_panel_v12 - leaning sheet panels. Suction cannot seal on faces tilted 30-60 deg; wide finger pairs
 * (>= 80 mm) span two panels. Plan: built-in narrow pairs across one top edge, then our own crest grasps
 * (jaw squared to the edge, centred along it, room for both fingers), then flat-lying panels by suction. */
#include "../common/verra_skill.h"
#include <math.h>

typedef struct { float x, y, z, ux, uy, m; } ridge_t;

static float Z(const vr_frame_t *f, float x, float y)
{
    int i = (int)((x - f->x0) / f->res), j = (int)((y - f->y0) / f->res);
    i = i < 0 ? 0 : (i >= f->w ? f->w - 1 : i);
    j = j < 0 ? 0 : (j >= f->h ? f->h - 1 : j);
    return f->z[j * f->w + i];
}
static int grad(const vr_frame_t *f, float x, float y, float d, float *gx, float *gy)
{
    *gx = (Z(f, x + d, y) - Z(f, x - d, y)) / (2 * d);
    *gy = (Z(f, x, y + d) - Z(f, x, y - d)) / (2 * d);
    float m = hypotf(*gx, *gy);
    return m > 0.35f && m < 4.0f;
}
static int inside(const vr_frame_t *f, float x, float y, float mg)
{
    return x > f->tx0 + mg && x < f->tx1 - mg && y > f->ty0 + mg && y < f->ty1 - mg;
}
/* walk uphill along (ux,uy) from (x,y) to the crest */
static float top(const vr_frame_t *f, float x, float y, float ux, float uy, float *tx, float *ty)
{
    float best = -1.f; *tx = x; *ty = y;
    for (int k = 0; k < 90; k++) {
        float px = x + ux * 0.003f * k, py = y + uy * 0.003f * k;
        if (!inside(f, px, py, 0.002f)) break;
        float z = Z(f, px, py);
        if (z > best) { best = z; *tx = px; *ty = py; } else if (z < best - 0.010f) break;
    }
    return best;
}
/* how far the crest (height ~zc) runs along (rx,ry) from (x,y) */
static float run(const vr_frame_t *f, float x, float y, float rx, float ry, float zc)
{
    int k = 1;
    for (; k < 100; k++) {
        float px = x + rx * 0.003f * k, py = y + ry * 0.003f * k;
        if (!inside(f, px, py, 0.0f) || fabsf(Z(f, px, py) - zc) > 0.02f) break;
    }
    return 0.003f * (k - 1);
}
static void put(vr_plan_t *o, int tool, float x, float y, float z, float yaw, float open)
{
    vr_attempt_t *a = &o->a[o->n++];
    a->tool = (uint8_t)tool; a->nudge_first = 0; a->x = x; a->y = y; a->z = z; a->yaw = yaw; a->open = open;
    a->dwell_ms = tool == VS_FINGERS ? 400 : 300; a->approach_speed = 0.25f; a->press_mm = tool ? 0.f : 5.f;
}
static int near(const vr_plan_t *o, float x, float y)
{
    for (int q = 0; q < o->n; q++) if (hypotf(o->a[q].x - x, o->a[q].y - y) < 0.03f) return 1;
    return 0;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    ridge_t R[8]; int nr = 0, tried = 0;
    out->n = 0; out->note[0] = 0;
    for (float sy = f->ty0 + 0.015f; sy < f->ty1 - 0.012f && nr < 8 && tried < 60; sy += 0.024f)
    for (float sx = f->tx0 + 0.015f; sx < f->tx1 - 0.012f && nr < 8 && tried < 60; sx += 0.024f) {
        if (Z(f, sx, sy) < f->zfloor + 0.02f) continue;
        float gx, gy, hx, hy;
        if (!grad(f, sx, sy, 0.009f, &gx, &gy) || !grad(f, sx, sy, 0.015f, &hx, &hy)) continue;
        float m = hypotf(gx, gy), ux = gx / m, uy = gy / m;
        if ((hx * ux + hy * uy) / hypotf(hx, hy) < 0.9f) continue;   /* not a single plane here */
        int dup = 0;                                                  /* on the face of a crest we have */
        for (int q = 0; q < nr; q++) {
            float dx = sx - R[q].x, dy = sy - R[q].y, a = dx * R[q].ux + dy * R[q].uy, b = -dx * R[q].uy + dy * R[q].ux;
            if (a < 0.01f && a > -0.25f && fabsf(b) < 0.08f && ux * R[q].ux + uy * R[q].uy > 0.8f) dup = 1;
        }
        if (dup) continue;
        tried++;
        float tx, ty, tz = top(f, sx, sy, ux, uy, &tx, &ty);
        if (tz < f->zfloor + 0.06f) continue;                         /* not a standing panel */
        float ax = 0, ay = 0, am = 0; int na = 0;                     /* face direction below the crest */
        for (int k = -1; k <= 1; k++) {
            float px = tx - ux * 0.03f - uy * 0.03f * k, py = ty - uy * 0.03f + ux * 0.03f * k;
            if (!grad(f, px, py, 0.009f, &gx, &gy)) continue;
            float mm = hypotf(gx, gy);
            if ((gx * ux + gy * uy) / mm < 0.8f) continue;
            ax += gx; ay += gy; am += mm; na++;
        }
        if (na == 0) continue;
        m = am / na; float l = hypotf(ax, ay); ux = ax / l; uy = ay / l;
        tz = top(f, tx - ux * 0.04f, ty - uy * 0.04f, ux, uy, &tx, &ty);
        float px = tx - ux * 0.006f, py = ty - uy * 0.006f, zc = Z(f, px, py);
        float a1 = run(f, px, py, -uy, ux, zc), a2 = run(f, px, py, uy, -ux, zc), L = a1 + a2 + 0.003f;
        if (L < 0.09f || L > 0.27f) continue;
        float mx = px + (-uy) * 0.5f * (a1 - a2), my = py + ux * 0.5f * (a1 - a2);
        tz = top(f, mx - ux * 0.04f, my - uy * 0.04f, ux, uy, &tx, &ty);
        if (tz < f->zfloor + 0.06f) continue;
        for (int q = 0; q < nr; q++) if (hypotf(R[q].x - tx, R[q].y - ty) < 0.04f) dup = 1;
        if (dup) continue;
        R[nr].x = tx; R[nr].y = ty; R[nr].z = tz; R[nr].ux = ux; R[nr].uy = uy; R[nr].m = m; nr++;
    }
    for (int k = 0; k < 3; k++) {                         /* the built-in's narrow (one panel) pairs */
        int b = -1; float bs = -1e9f;
        for (int i = 0; i < n; i++) {
            if (c[i].tool != VS_FINGERS || c[i].open < 0.045f || c[i].open > 0.078f) continue;
            if (!inside(f, c[i].x, c[i].y, 0.002f) || near(out, c[i].x, c[i].y)) continue;
            float s = c[i].score + 2.f * (c[i].z - f->zfloor);
            if (s > bs) { bs = s; b = i; }
        }
        if (b < 0) break;
        put(out, VS_FINGERS, c[b].x, c[b].y, c[b].z, c[b].yaw, c[b].open);
    }
    int used[8] = {0}, cap = out->n + (out->n ? 1 : 2);   /* grasps on the crests, highest first */
    for (int k = 0; k < nr && out->n < cap && out->n < 5; k++) {
        int b = -1;
        for (int q = 0; q < nr; q++) if (!used[q] && (b < 0 || R[q].z > R[b].z)) b = q;
        used[b] = 1;
        ridge_t *r = &R[b];
        float cofs = fminf(0.02f / r->m + 0.004f, 0.03f);
        float gx = r->x - r->ux * cofs, gy = r->y - r->uy * cofs, z = r->z - 0.02f, open = 0.075f;
        float yaw = atan2f(r->uy, r->ux), d = open * 0.5f + VS_F_T * 0.5f;
        if (!inside(f, gx, gy, 0.004f) || z < f->zfloor + 0.01f) continue;
        if (!inside(f, gx + r->ux * d, gy + r->uy * d, 0.008f) || !inside(f, gx - r->ux * d, gy - r->uy * d, 0.008f)) continue;
        if (vs_finger_floor(f, gx + r->ux * d, gy + r->uy * d, yaw) > z - 0.003f) continue;
        if (vs_finger_floor(f, gx - r->ux * d, gy - r->uy * d, yaw) > z - 0.003f) continue;
        put(out, VS_FINGERS, gx, gy, z, yaw, open);
    }
    if (out->n == 0 && f->pass == 1) return 0;            /* stirred and still nothing: the built-in ladder */
    for (int i = 0, k = 0; i < n && k < 4 && out->n < 6; i++) {   /* flat-lying panels: suction */
        if (c[i].tool != VS_SUCTION || !inside(f, c[i].x, c[i].y, 0.004f)) continue;
        float cz = vs_cup_z(f, c[i].x, c[i].y);
        if (cz < f->zfloor + 0.006f) continue;            /* the tote floor, not a panel */
        k++;
        if (vs_slope_deg(f, c[i].x, c[i].y) > 12.f || vs_rough_mm(f, c[i].x, c[i].y) > 2.5f) continue;
        if (!near(out, c[i].x, c[i].y)) put(out, VS_SUCTION, c[i].x, c[i].y, cz, 0, 0);
    }
    for (int k = 0; k < 2 && out->n < 6; k++) {           /* backup: the built-in's best suction spots */
        int b = -1;
        for (int i = 0; i < n; i++)
            if (c[i].tool == VS_SUCTION && inside(f, c[i].x, c[i].y, 0.002f) && !near(out, c[i].x, c[i].y)
                && (b < 0 || c[i].score > c[b].score)) b = i;
        if (b < 0) break;
        put(out, VS_SUCTION, c[b].x, c[b].y, c[b].z, 0, 0);
    }
    if (out->n == 0) {                                   /* nothing safe in view: stir first, then plan again */
        float x, y, z; vs_highest(f, &x, &y, &z);
        if (!inside(f, x, y, 0.004f)) { x = 0.5f * (f->tx0 + f->tx1); y = 0.5f * (f->ty0 + f->ty1); }
        if (z > f->zfloor + 0.29f) z = f->zfloor + 0.29f;
        if (z < f->zfloor + 0.01f) z = f->zfloor + 0.01f;
        put(out, VS_FINGERS, x, y, z - 0.005f, 0, 0.06f);
        out->a[0].nudge_first = f->pass == 0;
    }
    const char *msg = "fingers across the top edge, centred";
    for (int i = 0; msg[i] && i < 63; i++) { out->note[i] = msg[i]; out->note[i + 1] = 0; }
    return out->n;
}
