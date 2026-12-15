/* lean_panel_v1 - steel sheet panels 240x170x9 mm, 1.0 kg, mostly standing/leaning in the tote.
 * A standing panel shows the camera only its 9 mm top edge or a steep face: the 36 mm cup cannot seal there
 * (field: suction held 14/64, fingers 28/42). Plan:
 *  1. a panel lying (nearly) flat: suction at the centroid of its flat face (centre of mass under the cup);
 *  2. fingers across the top edge of a standing panel, slid to the middle of that edge, narrow jaws first;
 *  3. else suction only where the cup fits a flat face well inside its edges; nothing: stir and look again.
 */
#include "../common/verra_skill.h"
#include <math.h>

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

static int inside(const vr_frame_t *f, float x, float y, float m)
{
    return x > f->tx0 + m && x < f->tx1 - m && y > f->ty0 + m && y < f->ty1 - m;
}

static int near_used(const vr_plan_t *o, float x, float y, float d)
{
    for (int q = 0; q < o->n; q++)
        if (hypotf(o->a[q].x - x, o->a[q].y - y) < d) return 1;
    return 0;
}

static void add(const vr_frame_t *f, vr_plan_t *o, int tool, float x, float y, float z, float yaw, float open)
{
    if (o->n >= VS_MAX_ATTEMPTS) return;
    vr_attempt_t *a = &o->a[o->n++];
    a->tool = (uint8_t)tool; a->nudge_first = 0;
    a->x = clampf(x, f->tx0 + 0.005f, f->tx1 - 0.005f);
    a->y = clampf(y, f->ty0 + 0.005f, f->ty1 - 0.005f);
    a->z = clampf(z, f->zfloor + 0.001f, f->zfloor + 0.295f);
    a->yaw = yaw; a->open = clampf(open, 0.02f, VS_F_MAXOPEN);
    if (tool == VS_SUCTION) { a->dwell_ms = 300; a->approach_speed = 0.15f; a->press_mm = 6.f; }
    else { a->dwell_ms = 400; a->approach_speed = 0.25f; a->press_mm = 0.f; }
}

static int finger_ok(const vr_frame_t *f, float x, float y, float z, float yaw, float open)
{
    float hx = cosf(yaw) * (open * 0.5f + VS_F_T * 0.5f), hy = sinf(yaw) * (open * 0.5f + VS_F_T * 0.5f);
    if (!inside(f, x - hx, y - hy, 0.002f) || !inside(f, x + hx, y + hy, 0.002f)) return 0;
    return vs_finger_floor(f, x - hx, y - hy, yaw) <= z - 0.003f &&
           vs_finger_floor(f, x + hx, y + hy, yaw) <= z - 0.003f;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    out->n = 0;
    if (n > VS_MAX_CANDS) n = VS_MAX_CANDS;
    if (n < 0) n = 0;

    /* 1. flat-lying panels: vs_patch on at most 3 distinct, locally flat suction seeds (bounded work);
     *    suction at the face centroid */
    float sx[3], sy[3]; int ns = 0, seen = 0;
    for (int i = 0; i < n && ns < 3 && seen < 10; i++) {
        if (c[i].tool != VS_SUCTION) continue;
        int dup = 0;
        for (int q = 0; q < ns; q++) if (hypotf(sx[q] - c[i].x, sy[q] - c[i].y) < 0.08f) dup = 1;
        if (dup) continue;
        seen++;
        if (vs_slope_deg(f, c[i].x, c[i].y) > 12.f) continue;
        sx[ns] = c[i].x; sy[ns] = c[i].y; ns++;
    }
    for (int q = 0; q < ns && out->n < 2; q++) {
        vs_patch_t p;
        if (!vs_patch(f, sx[q], sy[q], &p)) continue;
        if (p.area_m2 < 0.022f || p.area_m2 > 0.060f || p.tilt_deg > 12.f) continue;
        if (!inside(f, p.cx, p.cy, VS_CUP_R) || near_used(out, p.cx, p.cy, 0.06f)) continue;
        if (vs_slope_deg(f, p.cx, p.cy) > 12.f || vs_rough_mm(f, p.cx, p.cy) > 3.f) continue;
        if (vs_edge_dist(f, p.cx, p.cy) < 0.035f) continue;
        add(f, out, VS_SUCTION, p.cx, p.cy, vs_cup_z(f, p.cx, p.cy), 0, 0);
    }

    /* 2. fingers across the top edge, recentred along the edge, narrow and high first */
    int used[VS_MAX_CANDS] = {0};
    for (int k = 0; k < 4 && out->n < VS_MAX_ATTEMPTS; k++) {
        int best = -1; float bs = -1e9f;
        for (int i = 0; i < n; i++) {
            if (used[i] || c[i].tool != VS_FINGERS) continue;
            if (c[i].open < 0.025f || c[i].open > 0.105f) continue;
            float s = c[i].score + 2.f * (c[i].z - f->zfloor) - 6.f * fmaxf(0.f, c[i].open - 0.070f);
            if (near_used(out, c[i].x, c[i].y, 0.03f)) s -= 1.f;
            if (s > bs) { bs = s; best = i; }
        }
        if (best < 0) break;
        used[best] = 1;
        const vr_cand_t *b = &c[best];
        float x = b->x, y = b->y, z = b->z, cx, cy;
        float drop = fminf(0.03f, fmaxf(0.01f, 0.4f * (b->z - f->zfloor)));
        float len = vs_width(f, b->x, b->y, b->yaw + 1.5707963f, drop, &cx, &cy);
        if (len > 0.08f && len < 0.30f && hypotf(cx - b->x, cy - b->y) > 0.015f) {
            float nz = b->z + (vs_z(f, cx, cy) - vs_z(f, b->x, b->y));
            if (fabsf(nz - b->z) < 0.04f && finger_ok(f, cx, cy, nz, b->yaw, b->open)) {
                x = cx; y = cy; z = nz;
            }
        }
        if (!near_used(out, x, y, 0.02f)) add(f, out, VS_FINGERS, x, y, z, b->yaw, b->open);
        if ((x != b->x || y != b->y) && out->n < VS_MAX_ATTEMPTS && k == 0)
            add(f, out, VS_FINGERS, b->x, b->y, b->z, b->yaw, b->open);
    }

    /* 3. suction only where the cup sits fully on a flat face, well inside it */
    int ok[8], no = 0;
    for (int i = 0; i < n && no < 8 && out->n < VS_MAX_ATTEMPTS; i++) {
        if (c[i].tool != VS_SUCTION || !inside(f, c[i].x, c[i].y, VS_CUP_R)) continue;
        if (near_used(out, c[i].x, c[i].y, 0.04f)) continue;
        int dup = 0;
        for (int q = 0; q < no; q++) if (hypotf(c[ok[q]].x - c[i].x, c[ok[q]].y - c[i].y) < 0.03f) dup = 1;
        if (dup) continue;
        ok[no++] = i;
        if (vs_slope_deg(f, c[i].x, c[i].y) > 15.f || vs_rough_mm(f, c[i].x, c[i].y) > 3.f ||
            vs_edge_dist(f, c[i].x, c[i].y) < 0.04f) continue;
        if (out->n < VS_MAX_ATTEMPTS)
            add(f, out, VS_SUCTION, c[i].x, c[i].y, vs_cup_z(f, c[i].x, c[i].y), 0, 0);
        if (out->n >= 5) break;
    }

    if (out->n == 0) {           /* nothing we trust: stir first (once), else hand back the built-in's best */
        float x, y, z; vs_highest(f, &x, &y, &z);
        if (f->pass == 0) {
            add(f, out, VS_SUCTION, x, y, vs_cup_z(f, x, y), 0, 0);
            out->a[0].nudge_first = 1;
        } else {
            for (int i = 0; i < n && out->n < 3; i++)
                if (inside(f, c[i].x, c[i].y, 0.003f))
                    add(f, out, c[i].tool, c[i].x, c[i].y, c[i].z, c[i].yaw, c[i].open);
        }
    }
    const char *m = "panel: flat->cup centroid, standing->fingers mid-edge";
    for (int i = 0; m[i] && i < 63; i++) { out->note[i] = m[i]; out->note[i + 1] = 0; }
    return out->n;
}
