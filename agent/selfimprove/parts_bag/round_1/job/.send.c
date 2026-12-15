/* parts_bag_v2 - bag of loose parts (180x130x<=50 mm, 0.9 kg, parts collect at one end, porous, soft).
 * Porous fabric: the 18 mm cup rarely seals, so fingers first. Close ACROSS the bag (its narrow direction)
 * at its thick end, where the 0.65 kg of parts sit: the jaw line then passes near the centre of mass, no twist.
 * Soft bag: the thin seams squash, so always open fully (110 mm) and put the tips just above whatever is beside
 * the bag. The built-in's finger pairs (opened fully) go first, own grips fill in, tries spread over
 * different bags; then the built-in's best suction pick.
 */
#include "../../../common/verra_skill.h"
#include <math.h>
#include <string.h>

#define NT 40
typedef struct { float x, y, z, s, yaw, open; } pt_t;

static float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }
static int inside(const vr_frame_t *f, float x, float y, float m)
{
    return x > f->tx0 + m && x < f->tx1 - m && y > f->ty0 + m && y < f->ty1 - m;
}
static void push(pt_t *L, int *n, int cap, pt_t p)   /* keep the best `cap`, best first */
{
    int i;
    if (*n < cap) i = (*n)++;
    else { if (L[cap - 1].s >= p.s) return; i = cap - 1; }
    while (i > 0 && L[i - 1].s < p.s) { L[i] = L[i - 1]; i--; }
    L[i] = p;
}

/* a finger grip across the bag whose thick end is near (x,y); 1 if it fits */
static int grip(const vr_frame_t *f, float x, float y, pt_t *g)
{
    float bw = 1.f, bx = 0, by = 0, byaw = 0, cx = 0, cy = 0;
    for (int k = 0; k < 8; k++) {
        float yaw = k * 0.3926991f, w = vs_width(f, x, y, yaw, 0.f, &cx, &cy);
        if (w > 0.03f && w < bw) { bw = w; bx = cx; by = cy; byaw = yaw; }
    }
    if (bw > 0.125f) return 0;
    float cs = cosf(byaw), sn = sinf(byaw), px = -sn, py = cs;    /* p = along the bag */
    float ha = vs_z(f, bx + 0.04f * px, by + 0.04f * py), hb = vs_z(f, bx - 0.04f * px, by - 0.04f * py);
    float sh = ha < hb ? 0.015f : -0.015f;                        /* step toward the bag body (lower side) */
    bx += sh * px; by += sh * py;
    float w2 = vs_width(f, bx, by, byaw, 0.f, &cx, &cy);
    if (w2 > 0.03f && w2 < 0.125f) { bx = cx; by = cy; bw = w2; }
    float open = VS_F_MAXOPEN, d = 0.5f * open + 0.5f * VS_F_T;
    float x1 = bx + d * cs, y1 = by + d * sn, x2 = bx - d * cs, y2 = by - d * sn;
    if (!inside(f, bx, by, 0.02f) || !inside(f, x1, y1, 0.004f) || !inside(f, x2, y2, 0.004f)) return 0;
    float top = vs_z(f, bx, by);
    float fl = fmaxf(vs_finger_floor(f, x1, y1, byaw), vs_finger_floor(f, x2, y2, byaw));
    float zt = fmaxf(fl + 0.004f, f->zfloor + 0.004f);
    zt = fmaxf(zt, top - 0.035f);
    if (top - zt < 0.014f || fl > zt - 0.003f) return 0;          /* too little bite or no room */
    g->x = bx; g->y = by; g->z = zt; g->yaw = byaw; g->open = open;
    g->s = 10.f * (top - f->zfloor) + 20.f * (top - zt) - 3.f * bw;
    return 1;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int nc, vr_plan_t *out)
{
    pt_t T[NT], G[NT]; int nt = 0, ng = 0;
    float zf = f->zfloor;
    memset(out, 0, sizeof *out);
    for (float y = f->ty0 + 0.03f; y < f->ty1 - 0.03f; y += 0.012f)      /* local tops = thick ends */
        for (float x = f->tx0 + 0.03f; x < f->tx1 - 0.03f; x += 0.012f) {
            float z = vs_z(f, x, y), m = z;
            if (z < zf + 0.015f) continue;
            for (int k = 0; k < 8 && m <= z + 0.004f; k++)
                m = fmaxf(m, vs_z(f, x + 0.035f * cosf(k * 0.785398f), y + 0.035f * sinf(k * 0.785398f)));
            if (m > z + 0.004f) continue;
            pt_t p = { x, y, z, z, 0, 0 };
            push(T, &nt, NT, p);
        }
    for (int i = 0; i < nt; i++) { pt_t g = { 0, 0, 0, 0, 0, 0 }; if (grip(f, T[i].x, T[i].y, &g)) push(G, &ng, NT, g); }
    for (int i = 0; i < ng; i++) G[i].s -= 100.f;                     /* own grips only fill gaps */
    for (int i = 0; i < nc && i < VS_MAX_CANDS; i++)                  /* built-in finger pairs: these hold */
        if (c[i].tool == VS_FINGERS && inside(f, c[i].x, c[i].y, 0.02f)) {
            pt_t g = { c[i].x, c[i].y, c[i].z, 0, c[i].yaw, VS_F_MAXOPEN };
            g.s = 5.f * (c[i].z - zf) + 20.f * c[i].open + c[i].score;   /* wide = whole bag, top of pile */
            push(G, &ng, NT, g);
        }

    float hs = 0.3f, ts = 3, hf = 1, tf = 3;                             /* tool order from the cell's log */
    for (int i = 0; i < f->nlog; i++) {
        if (f->log[i].tool == VS_SUCTION) { ts += 1; hs += f->log[i].held; }
        else { tf += 1; hf += f->log[i].held; }
    }
    int fing_first = hf / tf >= hs / ts, used[VS_MAX_CANDS] = {0};
    for (int pass = 0; pass < 2; pass++) {
        int fing = (pass == 0) == fing_first;
        for (int k = 0; k < (fing ? 3 : 1) && out->n < VS_MAX_ATTEMPTS; k++) {
            pt_t p = { 0, 0, 0, 0, 0, 0 }; int ok = 0;
            if (fing) {
                for (int i = 0; i < ng && !ok; i++) {
                    int near = G[i].x > 100.f;                               /* already used */
                    for (int q = 0; q < out->n; q++)
                        if (hypotf(out->a[q].x - G[i].x, out->a[q].y - G[i].y) < 0.06f) near = 1;
                    if (!near) { p = G[i]; ok = 1; G[i].x = 1e3f; }
                }
            } else {
                int b = -1;
                for (int i = 0; i < nc && i < VS_MAX_CANDS; i++)
                    if (!used[i] && c[i].tool == VS_SUCTION && inside(f, c[i].x, c[i].y, 0.002f)
                        && (b < 0 || c[i].score > c[b].score)) b = i;
                if (b >= 0) { used[b] = 1; ok = 1; p.x = c[b].x; p.y = c[b].y; p.z = c[b].z; }
            }
            if (!ok) break;
            vr_attempt_t *a = &out->a[out->n++];
            a->tool = fing ? VS_FINGERS : VS_SUCTION;
            a->x = p.x; a->y = p.y; a->z = clampf(p.z, zf + 0.002f, zf + 0.29f);
            if (fing) { a->yaw = p.yaw; a->open = p.open; a->dwell_ms = 500; a->approach_speed = 0.2f; }
            else { a->dwell_ms = 1200; a->approach_speed = 0.1f; a->press_mm = 10.f; }
        }
    }
    if (out->n == 0) {                                                   /* nothing found: stir, cup on top */
        vr_attempt_t *a = &out->a[out->n++];
        float x, y, z; vs_highest(f, &x, &y, &z);
        a->tool = VS_SUCTION; a->nudge_first = f->pass == 0; a->dwell_ms = 1200;
        a->x = clampf(x, f->tx0 + 0.02f, f->tx1 - 0.02f); a->y = clampf(y, f->ty0 + 0.02f, f->ty1 - 0.02f);
        a->z = clampf(vs_cup_z(f, a->x, a->y), zf + 0.002f, zf + 0.29f); a->approach_speed = 0.1f; a->press_mm = 10.f;
    }
    int m = 0;                                                         /* never send anything out of range */
    for (int i = 0; i < out->n; i++)
        if (inside(f, out->a[i].x, out->a[i].y, 0.001f)) out->a[m++] = out->a[i];
    out->n = m;
    if (out->n == 0) return 0;                                         /* let the built-in decide */
    strncpy(out->note, fing_first ? "bag: fingers across thick end, then cup" : "bag: cup, then fingers", 63);
    return out->n;
}
