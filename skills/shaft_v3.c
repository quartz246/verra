/* shaft_v1 - gear shaft (steel cylinder, D 44 mm, L 250 mm, 0.95 kg) lying on its side.
 * A 36 mm cup on a 44 mm cylinder leaves ~9 mm of sag: suction never seals. Use the fingers, closing ACROSS the
 * shaft at the middle of its length (centre of mass on the jaw line), tips just below the shaft's centreline.
 * Shafts are found from the height map: greedy highest-point seeds, axis = direction of the longest width,
 * centre = midpoint along that axis; both finger slots must be free. Highest shaft first.
 */
#include "../common/verra_skill.h"
#include <math.h>

#define D_SH   0.044f
#define OPEN   0.074f

typedef struct { float x0, y0, x1, y1; } seg_t;

static float seg_dist(const seg_t *s, float x, float y)
{
    float vx = s->x1 - s->x0, vy = s->y1 - s->y0, l2 = vx * vx + vy * vy;
    float t = l2 > 1e-9f ? ((x - s->x0) * vx + (y - s->y0) * vy) / l2 : 0.f;
    t = t < 0 ? 0 : (t > 1 ? 1 : t);
    return hypotf(x - s->x0 - t * vx, y - s->y0 - t * vy);
}

static int fingers_free(const vr_frame_t *f, float x, float y, float yaw, float z)
{
    float r = OPEN * 0.5f + VS_F_T * 0.5f, c = cosf(yaw), s = sinf(yaw);
    return vs_finger_floor(f, x + r * c, y + r * s, yaw) <= z - 0.003f &&
           vs_finger_floor(f, x - r * c, y - r * s, yaw) <= z - 0.003f;
}

static int inside(const vr_frame_t *f, float x, float y)
{
    return x > f->tx0 + 0.005f && x < f->tx1 - 0.005f && y > f->ty0 + 0.005f && y < f->ty1 - 0.005f;
}

static void put(vr_plan_t *out, float x, float y, float z, float yaw, float open)
{
    vr_attempt_t *a = &out->a[out->n++];
    a->tool = VS_FINGERS; a->nudge_first = 0; a->dwell_ms = 500;
    a->x = x; a->y = y; a->z = z; a->yaw = yaw; a->open = open;
    a->approach_speed = 0.25f; a->press_mm = 0;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    seg_t done[10]; int nd = 0;
    out->n = 0; out->note[0] = 0;
    for (int it = 0; it < 10 && out->n < 4; it++) {
        /* seed: highest pixel not on a shaft already handled */
        float bx = 0, by = 0, bz = f->zfloor + 0.030f; int found = 0;
        for (int j = 0; j < f->h; j++) for (int i = 0; i < f->w; i++) {
            float z = f->z[j * f->w + i];
            if (z <= bz) continue;
            float x = f->x0 + (i + 0.5f) * f->res, y = f->y0 + (j + 0.5f) * f->res;
            if (!inside(f, x, y)) continue;
            int skip = 0;
            for (int q = 0; q < nd && !skip; q++) if (seg_dist(&done[q], x, y) < 0.030f) skip = 1;
            if (skip) continue;
            bx = x; by = y; bz = z; found = 1;
        }
        if (!found) break;
        /* axis: yaw with the longest width */
        float best = -1, ax = 0, cx, cy;
        for (int k = 0; k < 36; k++) {
            float yaw = k * 3.14159265f / 36.f;
            float w = vs_width(f, bx, by, yaw, 0.020f, &cx, &cy);
            if (w > best) { best = w; ax = yaw; }
        }
        for (int k = -4; k <= 4; k++) {
            float yaw = ax + k * 3.14159265f / 180.f;
            float w = vs_width(f, bx, by, yaw, 0.020f, &cx, &cy);
            if (w > best + 1e-4f) { best = w; ax = yaw; }
        }
        float mx = bx, my = by;
        float len = vs_width(f, bx, by, ax, 0.020f, &mx, &my);
        if (len < 0) { len = 0.06f; mx = bx; my = by; }
        float hl = (len > 0.27f ? 0.27f : len) * 0.5f;
        done[nd].x0 = mx - hl * cosf(ax); done[nd].y0 = my - hl * sinf(ax);
        done[nd].x1 = mx + hl * cosf(ax); done[nd].y1 = my + hl * sinf(ax); nd++;
        if (len < 0.10f) continue;                       /* not a lying shaft (or mostly hidden) */
        /* re-centre across the axis at the middle */
        float across = ax + 3.14159265f * 0.5f, gx = mx, gy = my;
        float wa = vs_width(f, mx, my, across, 0.015f, &gx, &gy);
        if (wa < 0.020f || wa > 0.060f) { gx = mx; gy = my; }
        float top = vs_z(f, gx, gy);
        if (top < f->zfloor + 0.030f) continue;
        float z = top - 0.026f;
        if (z < f->zfloor + 0.004f) z = f->zfloor + 0.004f;
        /* free finger slots: centre first, then small shifts along the axis, then slight yaw */
        static const float offs[] = { 0, 0.02f, -0.02f, 0.04f, -0.04f };
        static const float dyaw[] = { 0, 0.2f, -0.2f };
        int ok = 0;
        for (int a = 0; a < 5 && !ok; a++) for (int b = 0; b < 3 && !ok; b++) {
            float px = gx + offs[a] * cosf(ax), py = gy + offs[a] * sinf(ax), yw = across + dyaw[b];
            if (!inside(f, px, py)) continue;
            float zz = vs_z(f, px, py) - 0.026f;
            if (zz < f->zfloor + 0.004f) zz = f->zfloor + 0.004f;
            if (fingers_free(f, px, py, yw, zz)) { put(out, px, py, zz, yw, OPEN); ok = 1; }
        }
    }
    /* fall back to the built-in finger pairs that look like one shaft */
    for (int i = 0; i < n && out->n < 5; i++) {
        if (c[i].tool != VS_FINGERS || c[i].open < 0.045f || c[i].open > 0.100f) continue;
        if (!inside(f, c[i].x, c[i].y)) continue;
        int dup = 0;
        for (int q = 0; q < out->n; q++) if (hypotf(out->a[q].x - c[i].x, out->a[q].y - c[i].y) < 0.03f) dup = 1;
        if (!dup) put(out, c[i].x, c[i].y, c[i].z, c[i].yaw, c[i].open);
    }
    if (out->n == 0 && f->pass == 0) {
        float x, y, z; vs_highest(f, &x, &y, &z);
        put(out, x, y, z - 0.026f < f->zfloor ? f->zfloor : z - 0.026f, 0, OPEN);
        out->a[0].nudge_first = 1;
    }
    const char *m = "fingers across shaft middle";
    for (int i = 0; m[i] && i < 63; i++) { out->note[i] = m[i]; out->note[i + 1] = 0; }
    return out->n;
}
