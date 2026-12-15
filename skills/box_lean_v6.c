/* box_lean: closed carton 160x100x120 mm, 0.6 kg, standing tilted against the wall or other cartons.
 * Field: fingers never held (leaning sides are not square to the jaw and a 100 mm box barely fits a 110 mm
 * opening); suction held on faces that lie flat and missed on tilted faces. So: suction only, on the
 * least-tilted face in the tote, with the whole cup inside the face, near the face centre (no peel), one try
 * per face; if no face is flat enough, stir the tote first. */
#include "../common/verra_skill.h"
#include <math.h>

#define NB 6

static int near_cand(const vr_cand_t *c, int n, float x, float y)
{
    for (int q = 0; q < n; q++)
        if (fabsf(c[q].x - x) < 0.06f && fabsf(c[q].y - y) < 0.06f) return 1;
    return 0;
}
/* the area the built-in's own suction grid covers in the field (the arm's reach): tighter at the far walls */
#define RX0 0.022f
#define RX1 0.040f
#define RY0 0.038f
#define RY1 0.068f
static int ok_pt(const vr_frame_t *f, float x, float y, float z)
{
    return x >= f->tx0 + RX0 && x <= f->tx1 - RX1 && y >= f->ty0 + RY0 && y <= f->ty1 - RY1 &&
           z >= f->zfloor + 0.01f && z <= f->zfloor + 0.28f;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *cands, int ncand, vr_plan_t *out)
{
    float bx[NB], by[NB], bs[NB]; int nb = 0;
    const float st = 0.012f;
    out->n = 0;
    for (float y = f->ty0 + RY0; y <= f->ty1 - RY1; y += st)
        for (float x = f->tx0 + RX0; x <= f->tx1 - RX1; x += st) {
            float z = vs_z(f, x, y);
            if (z < f->zfloor + 0.03f || z > f->zfloor + 0.28f) continue;   /* tote floor / too high */
            if (!near_cand(cands, ncand, x, y)) continue;       /* stay where the built-in reaches */
            float t = vs_slope_deg(f, x, y);
            if (t > 14.f) continue;
            float r = vs_rough_mm(f, x, y);
            if (r > 2.5f) continue;
            float e = vs_edge_dist(f, x, y);
            if (e < 0.021f) continue;                            /* cup must lie wholly on the face */
            float s = -t * 1.0f - r * 1.0f + (e > 0.05f ? 0.05f : e) * 100.f + (z - f->zfloor) * 5.f;
            /* keep top NB, one per spot */
            int k, dup = -1;
            for (k = 0; k < nb; k++)
                if (fabsf(bx[k] - x) < 0.05f && fabsf(by[k] - y) < 0.05f) { dup = k; break; }
            if (dup >= 0) {
                if (s > bs[dup]) { bx[dup] = x; by[dup] = y; bs[dup] = s; }
                continue;
            }
            if (nb < NB) { k = nb++; }
            else {
                k = 0;
                for (int q = 1; q < NB; q++) if (bs[q] < bs[k]) k = q;
                if (bs[k] >= s) continue;
            }
            bx[k] = x; by[k] = y; bs[k] = s;
        }
    /* refine each to its face centre (the carton's centre of mass is under it), then rank */
    float rx[NB], ry[NB], rs[NB]; int nr = 0;
    for (int k = 0; k < nb; k++) {
        vs_patch_t p; float x = bx[k], y = by[k], s = bs[k];
        if (vs_patch(f, x, y, &p)) {
            if (p.area_m2 < 0.0035f) s -= 5.f;                   /* too small to be a carton face */
            float cx = p.cx, cy = p.cy;
            if (ok_pt(f, cx, cy, vs_cup_z(f, cx, cy)) && vs_slope_deg(f, cx, cy) < 14.f && vs_edge_dist(f, cx, cy) >= 0.021f &&
                vs_rough_mm(f, cx, cy) < 2.5f && near_cand(cands, ncand, cx, cy)) { x = cx; y = cy; }
            s -= p.tilt_deg * 0.5f;
        }
        int dup = 0;
        for (int q = 0; q < nr; q++) if (hypotf(rx[q] - x, ry[q] - y) < 0.04f) dup = 1;
        if (dup) continue;
        rx[nr] = x; ry[nr] = y; rs[nr] = s; nr++;
    }
    for (int i = 0; i < nr; i++)                                  /* sort best first */
        for (int j = i + 1; j < nr; j++)
            if (rs[j] > rs[i]) {
                float t;
                t = rx[i]; rx[i] = rx[j]; rx[j] = t; t = ry[i]; ry[i] = ry[j]; ry[j] = t;
                t = rs[i]; rs[i] = rs[j]; rs[j] = t;
            }
    /* a miss disturbs the leaning stack, so a second point on the same frame rarely holds:
     * first frame: one try, then stir and replan; after the stir: two tries */
    int lim = f->pass ? 2 : 1;
    for (int i = 0; i < nr && out->n < lim; i++) {
        float z = vs_cup_z(f, rx[i], ry[i]);
        if (!ok_pt(f, rx[i], ry[i], z)) continue;
        vr_attempt_t *a = &out->a[out->n++];
        a->tool = VS_SUCTION; a->nudge_first = 0; a->dwell_ms = 300;
        a->x = rx[i]; a->y = ry[i]; a->z = z; a->yaw = 0; a->open = 0;
        a->approach_speed = 0.2f; a->press_mm = 6.f;
    }
    if (out->n == 1 && f->pass == 0) {                            /* then stir: re-planned on the new frame */
        out->a[1] = out->a[0];
        out->a[1].nudge_first = 1;
        out->n = 2;
    }
    if (out->n == 0) {
        if (f->pass) {                                            /* still nothing flat: built-in suction points */
            for (int i = 0; i < ncand && out->n < 2; i++) {
                if (cands[i].tool != VS_SUCTION || !ok_pt(f, cands[i].x, cands[i].y, cands[i].z)) continue;
                vr_attempt_t *a = &out->a[out->n++];
                a->tool = VS_SUCTION; a->nudge_first = 0; a->dwell_ms = 300;
                a->x = cands[i].x; a->y = cands[i].y; a->z = cands[i].z; a->yaw = 0; a->open = 0;
                a->approach_speed = 0.2f; a->press_mm = 6.f;
            }
        }
    }
    if (out->n == 0) {
        /* stir, then replan: aim at the middle of the reachable area */
        float x = 0.5f * (f->tx0 + RX0 + f->tx1 - RX1), y = 0.5f * (f->ty0 + RY0 + f->ty1 - RY1);
        float z = fminf(fmaxf(vs_cup_z(f, x, y), f->zfloor + 0.01f), f->zfloor + 0.28f);
        vr_attempt_t *a = &out->a[out->n++];
        a->tool = VS_SUCTION; a->nudge_first = (uint8_t)(f->pass == 0); a->dwell_ms = 300;
        a->x = x; a->y = y; a->z = z; a->yaw = 0; a->open = 0;
        a->approach_speed = 0.2f; a->press_mm = 6.f;
    }
    const char *msg = "suction on flattest carton face, centred";
    for (int i = 0; msg[i] && i < 63; i++) { out->note[i] = msg[i]; out->note[i + 1] = 0; }
    return out->n;
}
