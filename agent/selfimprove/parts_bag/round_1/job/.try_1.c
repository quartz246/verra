/* parts_bag_v1 - bag of loose parts (180x130x<=50 mm, 0.9 kg, parts collect at one end, porous, soft).
 * The heavy end is the thick lump of each bag: grasp there so the centre of mass is under the tool.
 * Suction: flat, smooth spot on the lump of the topmost bags, full press and long dwell (porous bag leaks).
 * Fingers: close across the lump where it is narrow enough, tips well below its top, both fingers free.
 * Order the two tools by what has been holding on this cell (f->log), spread tries over different bags.
 */
#include "verra_skill.h"
#include <math.h>
#include <string.h>

#define NC 48
typedef struct { float x, y, z, s, yaw, open; } pt_t;

static float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }

static int inside(const vr_frame_t *f, float x, float y, float m)
{
    return x > f->tx0 + m && x < f->tx1 - m && y > f->ty0 + m && y < f->ty1 - m;
}

/* keep the best NC points, best first */
static void push(pt_t *L, int *n, pt_t p)
{
    int i;
    if (*n < NC) i = (*n)++;
    else { if (L[NC - 1].s >= p.s) return; i = NC - 1; }
    while (i > 0 && L[i - 1].s < p.s) { L[i] = L[i - 1]; i--; }
    L[i] = p;
}

/* how close (x,y) is to the top of its own bump: height minus the max height within r */
static float lumpness(const vr_frame_t *f, float x, float y, float z, float r)
{
    float m = z;
    for (int k = 0; k < 8; k++) {
        float a = k * 0.7853982f;
        float h = vs_z(f, x + r * cosf(a), y + r * sinf(a));
        if (h > m) m = h;
    }
    return z - m;  /* 0 at a local top, negative on a slope away from it */
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int nc, vr_plan_t *out)
{
    pt_t S[NC], F[NC]; int ns = 0, nf = 0;
    float zf = f->zfloor;
    memset(out, 0, sizeof *out);
    for (float y = f->ty0 + 0.025f; y < f->ty1 - 0.025f; y += 0.009f)
        for (float x = f->tx0 + 0.025f; x < f->tx1 - 0.025f; x += 0.009f) {
            float z = vs_z(f, x, y);
            if (z < zf + 0.012f) continue;                         /* tote floor */
            float lp = lumpness(f, x, y, z, 0.035f);
            if (lp < -0.012f) continue;                            /* not on a bag's thick end */
            float sl = vs_slope_deg(f, x, y), ro = vs_rough_mm(f, x, y);
            float ed = vs_edge_dist(f, x, y);
            if (sl < 14.f && ro < 3.0f && ed > 0.022f) {
                pt_t p = { x, y, vs_cup_z(f, x, y), 0, 0, 0 };
                p.s = 10.f * (z - zf) + 30.f * lp -0.03f * sl - 0.15f * ro + 2.f * fminf(ed, 0.05f);
                push(S, &ns, p);
            }
            /* fingers across the lump: narrowest direction that fits and has room for both fingers */
            float bw = 1.f, bx = 0, by = 0, byaw = 0;
            for (int k = 0; k < 8; k++) {
                float yaw = k * 0.3926991f, cx, cy;
                float w = vs_width(f, x, y, yaw, 0.f, &cx, &cy);
                if (w < 0.03f || w > 0.092f || w >= bw) continue;
                bw = w; bx = cx; by = cy; byaw = yaw;
            }
            if (bw < 1.f && inside(f, bx, by, 0.02f)) {
                float open = fminf(bw + 0.016f, VS_F_MAXOPEN);
                float zt = fmaxf(zf + 0.006f, vs_z(f, bx, by) - fminf(0.025f, 0.5f * (z - zf)));
                float d = 0.5f * open + 0.5f * VS_F_T, cs = cosf(byaw), sn = sinf(byaw);
                float f1 = vs_finger_floor(f, bx + d * cs, by + d * sn, byaw);
                float f2 = vs_finger_floor(f, bx - d * cs, by - d * sn, byaw);
                if (f1 <= zt - 0.003f && f2 <= zt - 0.003f && inside(f, bx + d * cs, by + d * sn, 0.005f)
                    && inside(f, bx - d * cs, by - d * sn, 0.005f)) {
                    pt_t p = { bx, by, zt, 10.f * (z - zf) + 30.f * lp - 2.f * bw, byaw, open };
                    push(F, &nf, p);
                }
            }
        }
    /* tool preference from the cell's log */
    float hs = 1, ts = 2, hf = 1, tf = 2;
    for (int i = 0; i < f->nlog; i++) {
        if (f->log[i].tool == VS_SUCTION) { ts += 1; hs += f->log[i].held; }
        else { tf += 1; hf += f->log[i].held; }
    }
    int fing_first = hf / tf > hs / ts;
    for (int pass = 0; pass < 2; pass++) {
        int fing = (pass == 0) == fing_first;
        pt_t *L = fing ? F : S; int n = fing ? nf : ns, took = 0;
        for (int i = 0; i < n && took < 3 && out->n < VS_MAX_ATTEMPTS; i++) {
            int near = 0;
            for (int q = 0; q < out->n; q++)
                if (hypotf(out->a[q].x - L[i].x, out->a[q].y - L[i].y) < 0.07f) near = 1;
            if (near) continue;
            vr_attempt_t *a = &out->a[out->n++]; took++;
            a->tool = fing ? VS_FINGERS : VS_SUCTION;
            a->x = L[i].x; a->y = L[i].y;
            a->z = clampf(L[i].z, zf + 0.002f, zf + 0.29f);
            if (fing) {
                a->yaw = L[i].yaw; a->open = L[i].open;
                a->dwell_ms = 500; a->approach_speed = 0.2f; a->press_mm = 0;
            } else {
                a->dwell_ms = 1500; a->approach_speed = 0.08f; a->press_mm = 12.f;
            }
        }
    }
    if (out->n == 0 && f->pass == 0) {
        vr_attempt_t *a = &out->a[out->n++];
        float x, y, z; vs_highest(f, &x, &y, &z);
        a->tool = VS_SUCTION; a->nudge_first = 1; a->dwell_ms = 1500;
        a->x = clampf(x, f->tx0 + 0.02f, f->tx1 - 0.02f); a->y = clampf(y, f->ty0 + 0.02f, f->ty1 - 0.02f);
        a->z = clampf(vs_cup_z(f, a->x, a->y), zf + 0.002f, zf + 0.29f);
        a->approach_speed = 0.08f; a->press_mm = 12.f;
    }
    (void)c; (void)nc;
    strncpy(out->note, fing_first ? "bag lump: fingers then cup" : "bag lump: cup then fingers", 63);
    return out->n;
}
