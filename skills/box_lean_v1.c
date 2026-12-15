/* box_lean_v1 - leaning cartons (160x100x120 mm, 0.6 kg).
 * Field: every finger try missed (the carton is as wide as the jaw opens, and leaning it is wider), suction held
 * when the cup sat on a flat-enough face. So: suction only, on the flattest, least-tilted faces, at the middle of
 * the face (centre of mass under the cup), highest cartons first, tries spread over different cartons.
 * No flat face in view: stir first; still none after the stir: the chooser's own best suction points. */
#include "../common/verra_skill.h"
#include <math.h>

#define MAXK 6

static void put_note(vr_plan_t *out, const char *m)
{
    int i = 0;
    for (; m[i] && i < 63; i++) out->note[i] = m[i];
    out->note[i] = 0;
}

static int inside(const vr_frame_t *f, float x, float y, float z, float m)
{
    return x >= f->tx0 + m && x <= f->tx1 - m && y >= f->ty0 + m && y <= f->ty1 - m &&
           z >= f->zfloor && z <= f->zfloor + 0.295f;
}

static float score_at(const vr_frame_t *f, float x, float y, float *zc)
{
    float z = vs_cup_z(f, x, y);
    if (!inside(f, x, y, z, VS_CUP_R + 0.006f) || z < f->zfloor + 0.03f) return -1e9f;
    float t = vs_slope_deg(f, x, y);
    if (t > 22.f) return -1e9f;
    float r = vs_rough_mm(f, x, y);
    if (r > 3.0f) return -1e9f;
    float e = vs_edge_dist(f, x, y);
    if (e < VS_CUP_R + 0.004f) return -1e9f;                           /* cup must lie on one face */
    *zc = z;
    /* flat first, then face middle, then on top of the pile */
    return -0.08f * t - 0.3f * r + 40.f * (e > 0.06f ? 0.06f : e) + 2.f * (z - f->zfloor);
}

static void add(vr_plan_t *out, float x, float y, float z, int nudge)
{
    vr_attempt_t *a = &out->a[out->n++];
    a->tool = VS_SUCTION; a->nudge_first = (uint8_t)nudge; a->dwell_ms = 300;
    a->x = x; a->y = y; a->z = z; a->yaw = 0; a->open = 0;
    a->approach_speed = 0.15f; a->press_mm = 8.f;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *cands, int ncand, vr_plan_t *out)
{
    float bx[MAXK], by[MAXK], bz[MAXK], bs[MAXK];
    int nb = 0;
    out->n = 0;
    float step = 0.009f;
    int nx = (int)((f->tx1 - f->tx0) / step), ny = (int)((f->ty1 - f->ty0) / step);
    if (nx > 120) nx = 120;
    if (ny > 120) ny = 120;
    for (int pass = 0; pass < 2; pass++) {
        int lim = pass == 0 ? nx * ny : ncand;
        for (int k = 0; k < lim; k++) {
            float x, y, z;
            if (pass == 0) { x = f->tx0 + (k % nx + 0.5f) * step; y = f->ty0 + (k / nx + 0.5f) * step; }
            else { if (cands[k].tool != VS_SUCTION) continue; x = cands[k].x; y = cands[k].y; }
            float s = score_at(f, x, y, &z);
            if (s < -1e8f) continue;
            int near = -1;                           /* keep the best per carton: points within 7 cm compete */
            for (int q = 0; q < nb; q++)
                if (hypotf(bx[q] - x, by[q] - y) < 0.07f) { near = q; break; }
            if (near >= 0) {
                if (s > bs[near]) { bx[near] = x; by[near] = y; bz[near] = z; bs[near] = s; }
                continue;
            }
            int slot = nb;
            if (nb == MAXK) {
                slot = 0;
                for (int q = 1; q < nb; q++) if (bs[q] < bs[slot]) slot = q;
                if (bs[slot] >= s) continue;
            } else nb++;
            bx[slot] = x; by[slot] = y; bz[slot] = z; bs[slot] = s;
        }
    }
    for (int k = 0; k < nb && out->n < 4; k++) {     /* best first, at most 4 */
        int b = -1;
        for (int q = 0; q < nb; q++) if (bs[q] > -1e8f && (b < 0 || bs[q] > bs[b])) b = q;
        if (b < 0) break;
        add(out, bx[b], by[b], bz[b], 0);
        bs[b] = -1e9f;
    }
    if (out->n == 0 && f->pass == 1) {              /* after a stir, still no flat face: chooser's suction points */
        int used[VS_MAX_CANDS] = {0};
        for (int t = 0; t < 2; t++) {
            int b = -1;
            for (int i = 0; i < ncand && i < VS_MAX_CANDS; i++)
                if (!used[i] && cands[i].tool == VS_SUCTION && inside(f, cands[i].x, cands[i].y, cands[i].z, 0.f) &&
                    (b < 0 || cands[i].score > cands[b].score)) b = i;
            if (b < 0) break;
            used[b] = 1;
            add(out, cands[b].x, cands[b].y, cands[b].z, 0);
        }
    }
    if (out->n == 0) {                               /* nothing: stir first (or after a stir, the top anyway) */
        float x, y, z, m = 0.03f;
        vs_highest(f, &x, &y, &z);
        x = x < f->tx0 + m ? f->tx0 + m : (x > f->tx1 - m ? f->tx1 - m : x);
        y = y < f->ty0 + m ? f->ty0 + m : (y > f->ty1 - m ? f->ty1 - m : y);
        z = vs_cup_z(f, x, y);
        if (z > f->zfloor + 0.29f) z = f->zfloor + 0.29f;
        if (z < f->zfloor) z = f->zfloor;
        add(out, x, y, z, f->pass == 0);
    }
    put_note(out, "suction on flat carton faces, face centre");
    return out->n;
}
