/* gear shaft v1 - 44 mm x 250 mm steel cylinder, 0.95 kg, lying loose.
 * A 18 mm cup on a 22 mm radius sags ~9 mm across the cup: no seal. Use the fingers, closing ACROSS the shaft
 * (yaw = narrowest width) at the middle of its length (centre of mass), tips below the shaft's equator,
 * only where both fingers have free room. Top shafts (nothing lying on them) first. */
#include "verra_skill.h"
#include <math.h>

#define PI_F 3.14159265f

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

/* both fingers fit down to z at centre (x,y) across yaw with opening op */
static int fingers_fit(const vr_frame_t *f, float x, float y, float yaw, float op, float z)
{
    float d = 0.5f * op + 0.5f * VS_F_T, c = cosf(yaw), s = sinf(yaw);
    return vs_finger_floor(f, x + d * c, y + d * s, yaw) <= z - 0.003f &&
           vs_finger_floor(f, x - d * c, y - d * s, yaw) <= z - 0.003f;
}

static void put(vr_plan_t *o, float x, float y, float z, float yaw, float op, int nudge)
{
    vr_attempt_t *a = &o->a[o->n++];
    a->tool = VS_FINGERS; a->nudge_first = (uint8_t)nudge; a->dwell_ms = 500;
    a->x = x; a->y = y; a->z = z; a->yaw = yaw; a->open = op;
    a->approach_speed = 0.2f; a->press_mm = 0;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    float sx[VS_MAX_CANDS + 1], sy[VS_MAX_CANDS + 1];
    float gx[VS_MAX_CANDS + 1], gy[VS_MAX_CANDS + 1], gz[VS_MAX_CANDS + 1], gw[VS_MAX_CANDS + 1],
          go[VS_MAX_CANDS + 1], gs[VS_MAX_CANDS + 1];
    int ns = 0, ng = 0;
    const float m = 0.008f, zlo = f->zfloor + 0.004f, zhi = f->zfloor + 0.295f;
    out->n = 0; out->note[0] = 0;
    { float hx, hy, hz; vs_highest(f, &hx, &hy, &hz); sx[ns] = hx; sy[ns++] = hy; }
    for (int i = 0; i < n && i < VS_MAX_CANDS && ns < VS_MAX_CANDS + 1; i++) { sx[ns] = c[i].x; sy[ns++] = c[i].y; }

    for (int k = 0; k < ns; k++) {
        float z0 = vs_z(f, sx[k], sy[k]);
        if (z0 - f->zfloor < 0.030f) continue;
        /* across-axis direction = narrowest width */
        float bw = 1e9f, by = 0, bx = sx[k], bb = sy[k];
        for (int a = 0; a < 12; a++) {
            float yaw = a * PI_F / 12.f, cx, cy, w = vs_width(f, sx[k], sy[k], yaw, 0.012f, &cx, &cy);
            if (w > 0 && w < bw) { bw = w; by = yaw; bx = cx; bb = cy; }
        }
        if (bw < 0.025f || bw > 0.056f) continue;
        /* walk along the axis on the top line to both ends */
        float ax = -sinf(by), ay = cosf(by), ztop = vs_z(f, bx, bb), ends[2];
        for (int sgn = 0; sgn < 2; sgn++) {
            float dir = sgn ? -1.f : 1.f, base = ztop, t = 0;
            for (t = 0.005f; t < 0.30f; t += 0.005f) {
                float h = vs_z(f, bx + dir * t * ax, bb + dir * t * ay);
                if (h < base - 0.012f) break;
                if (fabsf(h - base) < 0.006f) base = h;      /* follow a gently tilted shaft */
            }
            ends[sgn] = dir * (t - 0.005f);
        }
        float len = ends[0] - ends[1], mid = 0.5f * (ends[0] + ends[1]);
        if (len < 0.12f) continue;
        float px = bx + mid * ax, py = bb + mid * ay;
        /* re-centre across the axis at the middle */
        { float cx, cy, w = vs_width(f, px, py, by, 0.012f, &cx, &cy);
          if (w > 0.025f && w < 0.056f) { px = cx; py = cy; } }
        float zt = vs_z(f, px, py);
        if (fabsf(zt - ztop) > 0.025f) continue;            /* something else lies on it at the middle */
        /* try tip heights / openings / small shifts along the axis */
        int ok = 0; float fz = 0, fo = 0, qx = px, qy = py;
        static const float dz[3] = {0.032f, 0.027f, 0.036f}, op[2] = {0.072f, 0.062f}, sh[3] = {0, 0.02f, -0.02f};
        for (int s = 0; s < 3 && !ok; s++)
            for (int i = 0; i < 3 && !ok; i++)
                for (int j = 0; j < 2 && !ok; j++) {
                    float tx = px + sh[s] * ax, ty = py + sh[s] * ay, z = clampf(zt - dz[i], zlo, zhi);
                    if (fingers_fit(f, tx, ty, by, op[j], z)) { ok = 1; fz = z; fo = op[j]; qx = tx; qy = ty; }
                }
        if (!ok) continue;
        if (qx < f->tx0 + m || qx > f->tx1 - m || qy < f->ty0 + m || qy > f->ty1 - m) continue;
        float sc = 3.f * (zt - f->zfloor) - fabsf(len - 0.25f) - 5.f * fabsf(bw - 0.044f);
        int q = 0;
        while (q < ng && hypotf(gx[q] - qx, gy[q] - qy) >= 0.04f) q++;
        if (q < ng && sc <= gs[q]) continue;              /* same shaft, already have a better grasp */
        gx[q] = qx; gy[q] = qy; gz[q] = fz; gw[q] = by; go[q] = fo; gs[q] = sc;
        if (q == ng) ng++;
    }
    /* best first, up to 4 */
    int used[VS_MAX_CANDS + 1] = {0};
    for (int k = 0; k < 4; k++) {
        int b = -1;
        for (int i = 0; i < ng; i++) if (!used[i] && (b < 0 || gs[i] > gs[b])) b = i;
        if (b < 0) break;
        used[b] = 1;
        put(out, gx[b], gy[b], gz[b], gw[b], go[b], 0);
    }
    const char *msg = "fingers across shaft, mid-length";
    if (out->n == 0) {
        if (f->pass == 0) {                               /* nothing clean in view: stir, then plan again */
            float hx, hy, hz; vs_highest(f, &hx, &hy, &hz);
            put(out, clampf(hx, f->tx0 + m, f->tx1 - m), clampf(hy, f->ty0 + m, f->ty1 - m),
                clampf(hz - 0.03f, zlo, zhi), 0, 0.07f, 1);
            msg = "no clean shaft: nudge";
        } else {                                          /* after a nudge: built-in finger picks, fenced */
            for (int i = 0; i < n && out->n < 3; i++) {
                if (c[i].tool != VS_FINGERS) continue;
                put(out, clampf(c[i].x, f->tx0 + m, f->tx1 - m), clampf(c[i].y, f->ty0 + m, f->ty1 - m),
                    clampf(c[i].z, zlo, zhi), c[i].yaw, clampf(c[i].open, 0.03f, VS_F_MAXOPEN), 0);
            }
            msg = "fallback: built-in fingers";
        }
    }
    for (int i = 0; msg[i] && i < 63; i++) { out->note[i] = msg[i]; out->note[i + 1] = 0; }
    return out->n;
}
