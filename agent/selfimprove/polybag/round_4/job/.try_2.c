/* polybag_v6 - crumpled, porous polybags (200x150x<=50 mm, 0.3 kg).
 * Field (v5): fingers across bunched sections held ~47/53, suction ~12/57; almost all extra tries were long
 * suction series after a nudge on totes with only flat bags. A nudge costs no try and bunches bags: fingers after
 * a nudge held 11/13. So: own-scan fingers, then stir (within the cell's nudge budget: v6 run 1 showed > 3 nudges
 * per line ends the line) BEFORE any suction or built-in try; the full fallback list stays behind the stir so a
 * refused stir still has real attempts. Suction strictly centred on a whole bag, long settle. */
#include "verra_skill.h"
#include <math.h>
#include <string.h>

#define MAX_STIRS 2

typedef struct { float s, x, y, z, yaw, open; int tool; } cand_t;

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

/* finger grasp centred (x,y) across yaw opened to `open`; returns tip z or -1 if it does not fit */
static float finger_fit(const vr_frame_t *f, float x, float y, float yaw, float open, float ztop)
{
    float c = cosf(yaw), s = sinf(yaw), d = 0.5f * open + 0.5f * VS_F_T;
    float a = vs_finger_floor(f, x + c * d, y + s * d, yaw);
    float b = vs_finger_floor(f, x - c * d, y - s * d, yaw);
    float fl = (a > b ? a : b) + 0.004f;
    float z = ztop - 0.030f;
    if (z < fl) z = fl;
    if (z < f->zfloor + 0.004f) z = f->zfloor + 0.004f;
    if (ztop - z < 0.012f) return -1.f;         /* not enough of the bag between the fingers */
    return z;
}

static void push(cand_t *L, int *n, int cap, cand_t c)
{
    if (*n < cap) { L[(*n)++] = c; return; }
    int w = 0;
    for (int i = 1; i < cap; i++) if (L[i].s < L[w].s) w = i;
    if (c.s > L[w].s) L[w] = c;
}

static void fill(vr_attempt_t *a, int tool, float x, float y, float z, float yaw, float open)
{
    a->tool = (uint8_t)tool; a->x = x; a->y = y; a->z = z; a->nudge_first = 0;
    if (tool == VS_FINGERS) { a->yaw = yaw; a->open = open; a->dwell_ms = 500; a->approach_speed = 0.25f; a->press_mm = 0; }
    else { a->yaw = 0; a->open = 0; a->dwell_ms = 1500; a->approach_speed = 0.10f; a->press_mm = 10.f; }
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *cands, int ncand, vr_plan_t *out)
{
    cand_t F[48], S[32]; int nf = 0, ns = 0;
    float m = 0.012f, zcap = f->zfloor + 0.29f;
    float x0 = f->tx0 + m, x1 = f->tx1 - m, y0 = f->ty0 + m, y1 = f->ty1 - m;
    float hx, hy, hz; vs_highest(f, &hx, &hy, &hz);
    memset(out, 0, sizeof(*out));
    if (ncand > VS_MAX_CANDS) ncand = VS_MAX_CANDS;
    if (ncand < 0) ncand = 0;
    if (f->pass == 0) f->state[0] = 0;
    int stir = f->pass == 0 || f->state[0] < MAX_STIRS;   /* a nudge (no try spent) is still allowed */

    /* own scan: narrow (bunched) sections of high bags, centred along and across the jaw */
    for (float y = y0; y <= y1; y += 0.02f)
        for (float x = x0; x <= x1; x += 0.02f) {
            float zt = vs_z(f, x, y);
            if (zt < f->zfloor + 0.015f || zt < hz - 0.10f) continue;
            for (int q = 0; q < 8; q++) {
                float yaw = q * 0.3927f, px, py, cx, cy;
                float L = vs_width(f, x, y, yaw + 1.5708f, 0, &px, &py);   /* length along the jaw */
                if (L < 0.04f) continue;
                float w = vs_width(f, px, py, yaw, 0, &cx, &cy);           /* width across the jaw */
                if (w < 0.025f || w > 0.094f) continue;
                if (cx < x0 || cx > x1 || cy < y0 || cy > y1) continue;
                float zc = vs_z(f, cx, cy), op = clampf(w + 0.016f, 0.04f, VS_F_MAXOPEN);
                float z = finger_fit(f, cx, cy, yaw, op, zc);
                if (z < 0 || z > zcap) continue;                           /* clamped to the ceiling: misses */
                float s = 10.f + 3.f * (zc - f->zfloor) + 4.f * (zc - z) + 1.5f * fminf(L, 0.2f) - 2.f * w;
                cand_t k = { s, cx, cy, z, yaw, op, VS_FINGERS };
                push(F, &nf, 48, k);
            }
        }
    /* built-in finger pairs, re-checked: fallback only (scores stay far below the own scan's) */
    for (int i = 0; i < ncand; i++) {
        const vr_cand_t *c = &cands[i];
        if (c->tool != VS_FINGERS || c->open < 0.02f) continue;
        if (c->x < x0 || c->x > x1 || c->y < y0 || c->y > y1) continue;
        float zt = vs_z(f, c->x, c->y), op = clampf(c->open, 0.03f, VS_F_MAXOPEN);
        float z = finger_fit(f, c->x, c->y, c->yaw, op, zt);
        if (z < 0 || z > zcap) continue;
        cand_t k = { 0.5f * c->score + 2.f * (zt - f->zfloor), c->x, c->y, z, c->yaw, op, VS_FINGERS };
        push(F, &nf, 48, k);
    }
    /* suction: smooth flat spots near the middle of a whole-bag-sized patch */
    for (int i = 0; i < ncand + 600; i++) {
        float x, y, sc = 0;
        if (i < ncand) { if (cands[i].tool != VS_SUCTION) continue; x = cands[i].x; y = cands[i].y; sc = cands[i].score; }
        else { int k = i - ncand; x = x0 + (k % 30) * (x1 - x0) / 29.f; y = y0 + (k / 30) * (y1 - y0) / 19.f; }
        if (x < x0 || x > x1 || y < y0 || y > y1) continue;
        float zt = vs_cup_z(f, x, y);
        if (zt < f->zfloor + 0.008f) continue;
        float r = vs_rough_mm(f, x, y), sl = vs_slope_deg(f, x, y), e = vs_edge_dist(f, x, y);
        if (r > 3.5f || sl > 18.f || e < 0.025f) continue;
        vs_patch_t p; float s = 0.5f * sc + 6.f * e - 0.3f * r - 0.03f * sl + 2.f * (zt - f->zfloor);
        if (!vs_patch(f, x, y, &p)) s -= 5.f;
        else s -= 25.f * hypotf(x - p.cx, y - p.cy) + (p.area_m2 < 0.015f ? 2.f : 0.f);
        cand_t k = { s, x, y, zt, 0, 0, VS_SUCTION };
        push(S, &ns, 32, k);
    }

    /* attempts: fingers (up to 3), after a nudge up to 2 suction, then the built-in's candidates to fill */
    int nn = 0, nown = 0;
    for (int pass = 0; pass < 2; pass++) {
        cand_t *L = pass ? S : F; int n = pass ? ns : nf, want = pass ? (f->pass ? 2 : 0) : 3;
        for (int t = 0; t < want && nn < VS_MAX_ATTEMPTS; t++) {
            int b = -1; float bs = -1e9f;
            for (int i = 0; i < n; i++) {
                float s = L[i].s;
                for (int q = 0; q < nn; q++)
                    if (hypotf(out->a[q].x - L[i].x, out->a[q].y - L[i].y) < 0.05f) s -= 5.f;
                if (s > bs) { bs = s; b = i; }
            }
            if (b < 0 || bs < -2.f) break;
            if (!pass && bs >= 5.f && nown == nn) nown++;   /* own-scan grasp, ranked ahead of everything */
            fill(&out->a[nn++], L[b].tool, clampf(L[b].x, x0, x1), clampf(L[b].y, y0, y1),
                 clampf(L[b].z, f->zfloor + 0.002f, zcap), L[b].yaw, L[b].open);
            L[b].s = -1e9f;
        }
    }
    int usedc[VS_MAX_CANDS] = {0}, nlim = f->pass ? VS_MAX_ATTEMPTS : nn + 1;
    if (nlim > VS_MAX_ATTEMPTS) nlim = VS_MAX_ATTEMPTS;
    while (nn < nlim) {
        int b = -1; float bs = -1e9f;
        for (int i = 0; i < ncand; i++) {
            const vr_cand_t *c = &cands[i];
            if (usedc[i] || c->x < x0 || c->x > x1 || c->y < y0 || c->y > y1) continue;
            float s = c->score - (c->z > zcap ? 10.f : 0.f);
            for (int q = 0; q < nn; q++)
                if (hypotf(out->a[q].x - c->x, out->a[q].y - c->y) < 0.03f) s -= 5.f;
            if (s > bs) { bs = s; b = i; }
        }
        if (b < 0) break;
        usedc[b] = 1;
        const vr_cand_t *c = &cands[b];
        fill(&out->a[nn++], c->tool == VS_FINGERS ? VS_FINGERS : VS_SUCTION, c->x, c->y,
             clampf(c->z, f->zfloor + 0.002f, zcap), c->yaw, clampf(c->open, 0.01f, VS_F_MAXOPEN));
    }
    /* stir right after the own-scan finger grasps (before any weaker try) while the nudge budget lasts */
    if (stir) {
        if (nown >= nn) {
            if (nn >= VS_MAX_ATTEMPTS) nown = VS_MAX_ATTEMPTS - 1;
            else { fill(&out->a[nn++], VS_FINGERS, clampf(hx, x0, x1), clampf(hy, y0, y1),
                        clampf(hz - 0.03f, f->zfloor + 0.002f, zcap), 0, 0.08f); nown = nn - 1; }
        }
        out->a[nown].nudge_first = 1;
        if (f->pass) f->state[0]++;
    }
    if (nn == 0) {
        fill(&out->a[nn++], VS_FINGERS, clampf(hx, x0, x1), clampf(hy, y0, y1),
             clampf(hz - 0.03f, f->zfloor + 0.002f, zcap), 0, 0.08f);
    }
    out->n = nn;
    strncpy(out->note, "polybag v6: own fingers, stir before suction", 63);
    return nn;
}
