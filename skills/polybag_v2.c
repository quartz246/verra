/* polybag_v2 - crumpled polybag mailers (soft, wrinkled, porous, ~0.25 kg).
 * The built-in's suction points land on wrinkles and bunched folds. Instead of re-ranking them, scan the
 * height map for our own cup spots: smooth (low plane-fit deviation), level, well inside one flat face (cup
 * fully on the bag, near its middle -> centre of mass under the cup). Press the bellows into the soft film
 * and dwell longer so the porous bag seals. Spread tries across the tote; built-in candidates as fallback.
 */
#include "../common/verra_skill.h"
#include <math.h>
#include <string.h>

#define NB 6
static void put(vr_plan_t *o, const vr_frame_t *f, int tool, float x, float y, float z, float yaw, float op)
{
    vr_attempt_t *a = &o->a[o->n++];
    memset(a, 0, sizeof *a);
    float zmax = f->zfloor + 0.295f;
    if (z > zmax) z = zmax;
    if (z < f->zfloor + 0.001f) z = f->zfloor + 0.001f;
    a->tool = (uint8_t)tool; a->x = x; a->y = y; a->z = z;
    if (tool == VS_SUCTION) { a->dwell_ms = 900; a->press_mm = 10.f; a->approach_speed = 0.15f; }
    else { a->dwell_ms = 400; a->yaw = yaw; a->open = op > VS_F_MAXOPEN ? VS_F_MAXOPEN : op; a->approach_speed = 0.3f; }
}

static int far_from(const vr_plan_t *o, float x, float y, float d)
{
    for (int q = 0; q < o->n; q++)
        if (hypotf(o->a[q].x - x, o->a[q].y - y) < d) return 0;
    return 1;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    float bx[NB], by[NB], bz[NB], bs[NB]; int nb = 0;
    out->n = 0; out->note[0] = 0;
    float m = VS_CUP_R + 0.008f, step = 3.f * f->res;
    for (float y = f->ty0 + m; y <= f->ty1 - m; y += step)
        for (float x = f->tx0 + m; x <= f->tx1 - m; x += step) {
            float z = vs_cup_z(f, x, y), h = z - f->zfloor;
            if (h < 0.015f) continue;                         /* tote floor */
            float r = vs_rough_mm(f, x, y);
            if (r > 6.f) continue;                            /* wrinkle under the cup */
            float s = vs_slope_deg(f, x, y);
            if (s > 25.f) continue;
            float e = vs_edge_dist(f, x, y);
            if (e < VS_CUP_R + 0.004f) continue;              /* cup must sit on one face */
            float sc = -r / 2.f - s / 10.f + 25.f * e + 2.f * h;
            /* keep the NB best, each from a different place */
            int slot = -1;
            for (int k = 0; k < nb; k++)
                if (hypotf(bx[k] - x, by[k] - y) < 0.05f) { slot = (sc > bs[k]) ? k : -2; break; }
            if (slot == -2) continue;
            if (slot < 0) {
                if (nb < NB) slot = nb++;
                else {
                    int w = 0;
                    for (int k = 1; k < NB; k++) {
                        if (bs[k] < bs[w]) w = k;
                    }
                    if (sc <= bs[w]) continue;
                    slot = w;
                }
            }
            bx[slot] = x; by[slot] = y; bz[slot] = z; bs[slot] = sc;
        }
    /* own spots, best first, at most 4 */
    for (int k = 0; k < 4; k++) {
        int b = -1;
        for (int i = 0; i < nb; i++) if (bs[i] > -1e8f && (b < 0 || bs[i] > bs[b])) b = i;
        if (b < 0) break;
        if (far_from(out, bx[b], by[b], 0.045f)) put(out, f, VS_SUCTION, bx[b], by[b], bz[b], 0, 0);
        bs[b] = -1e9f;
    }
    /* fill with the built-in's best candidates, away from ours */
    int used[VS_MAX_CANDS] = {0};
    if (n > VS_MAX_CANDS) n = VS_MAX_CANDS;
    while (out->n < VS_MAX_ATTEMPTS) {
        int b = -1;
        for (int i = 0; i < n; i++) {
            if (used[i]) continue;
            if (c[i].x < f->tx0 || c[i].x > f->tx1 || c[i].y < f->ty0 || c[i].y > f->ty1) { used[i] = 1; continue; }
            if (b < 0 || c[i].score > c[b].score) b = i;
        }
        if (b < 0) break;
        used[b] = 1;
        if (!far_from(out, c[b].x, c[b].y, 0.03f)) continue;
        float z = c[b].z;
        if (c[b].tool == VS_SUCTION) z = vs_cup_z(f, c[b].x, c[b].y);
        put(out, f, c[b].tool, c[b].x, c[b].y, z, c[b].yaw, c[b].open);
    }
    if (out->n == 0) {                                     /* nothing at all: stir and look again */
        float x, y, z; vs_highest(f, &x, &y, &z);
        x = fminf(fmaxf(x, f->tx0 + m), f->tx1 - m);
        y = fminf(fmaxf(y, f->ty0 + m), f->ty1 - m);
        put(out, f, VS_SUCTION, x, y, vs_cup_z(f, x, y), 0, 0);
        out->a[0].nudge_first = (uint8_t)(f->pass == 0);
    }
    const char *t = "smooth face scan, press+dwell";
    for (int i = 0; t[i] && i < 63; i++) { out->note[i] = t[i]; out->note[i + 1] = 0; }
    return out->n;
}
