/* polybag_v1 - crumpled polybag (260x180 mm, 30-60 mm thick, 0.25 kg, wrinkled, slightly porous).
 * Suction only seals where the cup sits on a smooth, level part of ONE bag face, near the bag's middle (COM);
 * porous film wants a firm press and a vacuum settle. Bunched bags narrower than the jaw take the fingers well.
 * Plan: re-rank the built-in chooser's candidates with the cup-site geometry (wrinkles, tilt, edge, distance to
 * the face centroid), keep narrow finger pairs, spread the tries over different bags.
 */
#include "../common/verra_skill.h"
#include <math.h>
#include <string.h>

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    float sc[VS_MAX_CANDS]; int used[VS_MAX_CANDS];
    memset(out, 0, sizeof *out);
    if (n > VS_MAX_CANDS) n = VS_MAX_CANDS;
    for (int i = 0; i < n; i++) {
        used[i] = 0;
        float s = c[i].score;
        if (c[i].tool == VS_SUCTION) {
            float r = vs_rough_mm(f, c[i].x, c[i].y), sl = vs_slope_deg(f, c[i].x, c[i].y);
            float e = vs_edge_dist(f, c[i].x, c[i].y);
            s += 1.0f - 0.25f * r - 0.03f * sl;
            if (r > 5.f) s -= 1.0f;
            if (sl > 25.f) s -= 1.0f;
            if (e < VS_CUP_R) s -= 0.5f + 30.f * (VS_CUP_R - e);
            vs_patch_t pt;
            if (vs_patch(f, c[i].x, c[i].y, &pt)) {
                float d = hypotf(pt.cx - c[i].x, pt.cy - c[i].y);
                s -= 4.f * d;                                  /* 50 mm off the COM costs 0.2 */
                if (pt.area_m2 < 0.004f) s -= 0.5f;            /* a scrap of face, not a bag top */
            }
        } else {
            if (c[i].open > 0.106f || c[i].open < 0.015f) { used[i] = 1; continue; }
            s += 1.2f;                                         /* fingers held 75% vs suction 37% */
        }
        sc[i] = s;
    }
    for (int t = 0; t < 5; t++) {
        int b = -1; float bs = -1e9f;
        for (int i = 0; i < n; i++) {
            if (used[i]) continue;
            float s = sc[i];
            for (int q = 0; q < out->n; q++) {
                float d = hypotf(out->a[q].x - c[i].x, out->a[q].y - c[i].y);
                if (d < 0.06f) s -= 1.0f * (1.f - d / 0.06f) + 0.2f;
            }
            if (s > bs) { bs = s; b = i; }
        }
        if (b < 0) break;
        used[b] = 1;
        vr_attempt_t *a = &out->a[out->n++];
        float z = c[b].z, zmax = f->zfloor + 0.295f;
        if (z > zmax) z = zmax;
        if (z < f->zfloor + 0.002f) z = f->zfloor + 0.002f;
        a->tool = c[b].tool; a->x = c[b].x; a->y = c[b].y; a->z = z;
        if (c[b].tool == VS_SUCTION) {
            a->z = vs_cup_z(f, c[b].x, c[b].y); if (a->z > zmax) a->z = zmax; if (a->z < f->zfloor + 0.002f) a->z = f->zfloor + 0.002f;
            a->dwell_ms = 700; a->approach_speed = 0.15f; a->press_mm = 8.f;
        } else { a->dwell_ms = 500; a->approach_speed = 0.25f; a->yaw = c[b].yaw; a->open = c[b].open; }
    }
    if (out->n == 0) return 0;
    strcpy(out->note, "polybag: reranked smooth faces, firm press");
    return out->n;
}
