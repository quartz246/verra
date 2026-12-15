/* shaft_v1 - gear shaft (44 mm x 250 mm steel cylinder, 0.95 kg).
 * An 18 mm cup never seals on a 44 mm cylinder (~9 mm sag across the cup), so fingers only, no tool change.
 * For each built-in finger pair: square the yaw to the shaft (narrowest width), find the shaft's length along
 * its axis and move the jaw to its middle (centre of mass: no twist), tips below the equator, both fingers free.
 * One attempt per shaft, top of the pile first; nothing found -> nudge first.
 */
#include "../common/verra_skill.h"
#include <math.h>
#include <string.h>

#define SHAFT_D 0.044f

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

/* check both fingers fit down to z at centre (x,y) */
static int fingers_free(const vr_frame_t *f, float x, float y, float yaw, float open, float z)
{
    float r = 0.5f * open + 0.5f * VS_F_T, c = cosf(yaw), s = sinf(yaw);
    return vs_finger_floor(f, x + r * c, y + r * s, yaw) <= z - 0.003f &&
           vs_finger_floor(f, x - r * c, y - r * s, yaw) <= z - 0.003f;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    float px[VS_MAX_CANDS], py[VS_MAX_CANDS], pz[VS_MAX_CANDS], pyaw[VS_MAX_CANDS], po[VS_MAX_CANDS], ps[VS_MAX_CANDS];
    int np = 0, ntried = 0;
    const float m = 0.008f;
    memset(out, 0, sizeof(*out));
    if (n > VS_MAX_CANDS) n = VS_MAX_CANDS;
    for (int i = 0; i < n && ntried < 48; i++) {
        if (c[i].tool != VS_FINGERS) continue;
        ntried++;
        /* 1. square the jaw to the shaft: narrowest plausible width over a small yaw sweep */
        float bw = 1.f, byaw = c[i].yaw, bx = c[i].x, by = c[i].y;
        for (int k = -4; k <= 4; k++) {
            float yw = c[i].yaw + 0.1f * k, cx, cy;
            float w = vs_width(f, c[i].x, c[i].y, yw, 0, &cx, &cy);
            if (w > 0.030f && w < 0.060f && w < bw) { bw = w; byaw = yw; bx = cx; by = cy; }
        }
        if (bw > 0.06f) continue;                                   /* not one shaft across the jaw */
        /* 2. length along the axis -> middle of the shaft */
        float ax = byaw + 1.5707963f, mx, my, pen = 0.f;
        float L = vs_width(f, bx, by, ax, 0, &mx, &my);
        if (L > 0.20f && L < 0.29f) { bx = mx; by = my; }           /* whole shaft visible: go to its middle */
        else if (L >= 0.29f) { pen += 0.3f; }                       /* touching end to end / crossing: stay */
        else pen += 0.6f;                                           /* partly covered by another shaft */
        /* re-centre across at the new point */
        { float cx, cy, w = vs_width(f, bx, by, byaw, 0, &cx, &cy);
          if (w > 0.030f && w < 0.060f) { bx = cx; by = cy; bw = w; } }
        /* 3. tips below the equator, fingers free on both sides; slide along the axis if blocked */
        float open = clampf(bw + 0.026f, 0.066f, VS_F_MAXOPEN);
        int ok = 0; float gx = bx, gy = by, gz = 0;
        for (int k = 0; k < 7 && !ok; k++) {
            float d = 0.015f * ((k + 1) / 2) * ((k & 1) ? 1.f : -1.f);
            float x = clampf(bx + d * cosf(ax), f->tx0 + m, f->tx1 - m), y = clampf(by + d * sinf(ax), f->ty0 + m, f->ty1 - m);
            float top = vs_z(f, x, y);
            float z = clampf(top - 0.030f, f->zfloor + 0.006f, f->zfloor + 0.29f);
            if (top - f->zfloor < 0.030f) break;                    /* no shaft here */
            if (fingers_free(f, x, y, byaw, open, z)) { ok = 1; gx = x; gy = y; gz = z; pen += 2.f * fabsf(d); }
        }
        if (!ok) continue;
        /* one plan per shaft */
        int dup = -1;
        for (int q = 0; q < np; q++) if (hypotf(px[q] - gx, py[q] - gy) < 0.04f) { dup = q; break; }
        float s = 4.f * (gz - f->zfloor) - pen + 0.2f * c[i].score;
        if (dup >= 0) { if (s <= ps[dup]) continue; } else { dup = np++; }
        px[dup] = gx; py[dup] = gy; pz[dup] = gz; pyaw[dup] = byaw; po[dup] = open; ps[dup] = s;
    }
    /* best first, up to 5 */
    for (int k = 0; k < 5 && np > 0; k++) {
        int b = -1;
        for (int q = 0; q < np; q++) if (ps[q] > -1e8f && (b < 0 || ps[q] > ps[b])) b = q;
        if (b < 0) break;
        vr_attempt_t *a = &out->a[out->n++];
        a->tool = VS_FINGERS; a->dwell_ms = 500; a->x = px[b]; a->y = py[b]; a->z = pz[b];
        a->yaw = pyaw[b]; a->open = po[b]; a->approach_speed = 0.25f; ps[b] = -1e9f;
    }
    if (out->n == 0 && f->pass == 0) {                              /* nothing clean in view: stir first */
        float x, y, z; vs_highest(f, &x, &y, &z);
        vr_attempt_t *a = &out->a[out->n++];
        a->tool = VS_FINGERS; a->nudge_first = 1; a->dwell_ms = 500;
        a->x = clampf(x, f->tx0 + m, f->tx1 - m); a->y = clampf(y, f->ty0 + m, f->ty1 - m);
        a->z = clampf(z - 0.030f, f->zfloor + 0.006f, f->zfloor + 0.29f);
        a->yaw = 0; a->open = 0.07f; a->approach_speed = 0.25f;
    }
    for (int i = 0; i < n && out->n < 3 && f->pass == 1 && np == 0; i++) {   /* after a nudge: raw pairs */
        if (c[i].tool != VS_FINGERS) continue;
        vr_attempt_t *a = &out->a[out->n++];
        a->tool = VS_FINGERS; a->dwell_ms = 500;
        a->x = clampf(c[i].x, f->tx0 + m, f->tx1 - m); a->y = clampf(c[i].y, f->ty0 + m, f->ty1 - m);
        a->z = clampf(c[i].z, f->zfloor + 0.006f, f->zfloor + 0.29f);
        a->yaw = c[i].yaw; a->open = clampf(c[i].open, 0.05f, VS_F_MAXOPEN); a->approach_speed = 0.25f;
    }
    strncpy(out->note, "fingers at shaft middle, squared, no suction", 63);
    return out->n;
}
