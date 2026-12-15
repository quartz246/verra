/* polybag_v1 - crumpled, porous polybags (200x150x<=50 mm, 0.3 kg).
 * Suction rarely seals on the wrinkled porous film (field: 34% held), fingers hold (field: 70%) but the built-in
 * only reaches them as a late fallback. So: fingers first, across a narrow (bunched) section of the top bag,
 * centred along the jaw, with both finger slots checked free; then suction only on flat smooth patches near
 * the patch middle, long dwell + press for the porous film. Nudge when nothing fits.
 */
#include "../../../common/verra_skill.h"
#include <math.h>
#include <string.h>

typedef struct { float s, x, y, z, yaw, open; int tool; } cand_t;

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

/* check a finger grasp centred (x,y) across yaw opened to `open`; returns tip z or -1 if it does not fit */
static float finger_fit(const vr_frame_t *f, float x, float y, float yaw, float open, float ztop)
{
    float c = cosf(yaw), s = sinf(yaw), d = 0.5f * open + 0.5f * VS_F_T;
    float a = vs_finger_floor(f, x + c * d, y + s * d, yaw);
    float b = vs_finger_floor(f, x - c * d, y - s * d, yaw);
    float fl = (a > b ? a : b) + 0.004f;
    float z = ztop - 0.030f;
    if (z < fl) z = fl;
    if (z < f->zfloor + 0.004f) z = f->zfloor + 0.004f;
    if (ztop - z < 0.012f) return -1.f;          /* not enough of the bag between the fingers */
    return z;
}

static void push(cand_t *L, int *n, int cap, cand_t c)
{
    if (*n < cap) { L[(*n)++] = c; return; }
    int w = 0;
    for (int i = 1; i < cap; i++) if (L[i].s < L[w].s) w = i;
    if (c.s > L[w].s) L[w] = c;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *cands, int ncand, vr_plan_t *out)
{
    cand_t F[48], S[32]; int nf = 0, ns = 0;
    float m = 0.012f;
    float x0 = f->tx0 + m, x1 = f->tx1 - m, y0 = f->ty0 + m, y1 = f->ty1 - m;
    float hx, hy, hz; vs_highest(f, &hx, &hy, &hz);
    memset(out, 0, sizeof(*out));

    /* built-in finger pairs, re-checked */
    for (int i = 0; i < ncand && i < VS_MAX_CANDS; i++) {
        const vr_cand_t *c = &cands[i];
        if (c->tool != VS_FINGERS || c->open < 0.02f) continue;
        float zt = vs_z(f, c->x, c->y), op = clampf(c->open, 0.03f, VS_F_MAXOPEN);
        float z = finger_fit(f, c->x, c->y, c->yaw, op, zt);
        if (z < 0) continue;
        cand_t k = { 1.0f + c->score + 3.f * (zt - f->zfloor), c->x, c->y, z, c->yaw, op, VS_FINGERS };
        push(F, &nf, 48, k);
    }
    /* own scan: narrow sections of high bags */
    for (float y = y0; y <= y1; y += 0.022f)
        for (float x = x0; x <= x1; x += 0.022f) {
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
                if (z < 0) continue;
                float s = 3.f * (zc - f->zfloor) + 4.f * (zc - z) + 1.5f * fminf(L, 0.2f) - 2.f * w;
                cand_t k = { s, cx, cy, z, yaw, op, VS_FINGERS };
                push(F, &nf, 48, k);
            }
        }
    /* suction: flat smooth spots, far from the patch edge (near the bag's middle) */
    for (int i = 0; i < ncand + 400; i++) {
        float x, y, sc = 0;
        if (i < ncand) { if (cands[i].tool != VS_SUCTION) continue; x = cands[i].x; y = cands[i].y; sc = cands[i].score; }
        else { int k = i - ncand; x = x0 + (k % 25) * (x1 - x0) / 24.f; y = y0 + (k / 25) * (y1 - y0) / 15.f; }
        if (x < x0 || x > x1 || y < y0 || y > y1) continue;
        float zt = vs_cup_z(f, x, y);
        if (zt < f->zfloor + 0.008f) continue;
        float r = vs_rough_mm(f, x, y), sl = vs_slope_deg(f, x, y), e = vs_edge_dist(f, x, y);
        if (r > 3.5f || sl > 18.f || e < 0.025f) continue;
        cand_t k = { 0.5f * sc + 10.f * e - 0.15f * r - 0.02f * sl + 2.f * (zt - f->zfloor), x, y, zt, 0, 0, VS_SUCTION };
        push(S, &ns, 32, k);
    }

    /* pick: up to 3 fingers then 2 suction, spread apart */
    int quota[2] = { 2, 3 }, nn = 0;
    for (int pass = 0; pass < 2; pass++) {
        cand_t *L = pass ? S : F; int n = pass ? ns : nf, want = pass ? quota[0] : quota[1];
        for (int t = 0; t < want && nn < VS_MAX_ATTEMPTS; t++) {
            int b = -1; float bs = -1e9f;
            for (int i = 0; i < n; i++) {
                float s = L[i].s;
                for (int q = 0; q < nn; q++)
                    if (hypotf(out->a[q].x - L[i].x, out->a[q].y - L[i].y) < 0.05f) s -= 5.f;
                if (s > bs) { bs = s; b = i; }
            }
            if (b < 0 || bs < -2.f) break;
            vr_attempt_t *a = &out->a[nn++];
            a->tool = (uint8_t)L[b].tool; a->nudge_first = 0;
            a->x = clampf(L[b].x, x0, x1); a->y = clampf(L[b].y, y0, y1);
            a->z = clampf(L[b].z, f->zfloor + 0.002f, f->zfloor + 0.29f);
            if (a->tool == VS_FINGERS) {
                a->yaw = L[b].yaw; a->open = L[b].open; a->dwell_ms = 500; a->approach_speed = 0.25f; a->press_mm = 0;
            } else {
                a->yaw = 0; a->open = 0; a->dwell_ms = 1200; a->approach_speed = 0.12f; a->press_mm = 8.f;
            }
            L[b].s = -1e9f;
        }
    }
    /* safety net: fill up with the built-in's own candidates, best score first, spread apart */
    int usedc[VS_MAX_CANDS] = {0};
    while (nn < 5) {
        int b = -1; float bs = -1e9f;
        for (int i = 0; i < ncand && i < VS_MAX_CANDS; i++) {
            if (usedc[i]) continue;
            float s = cands[i].score;
            for (int q = 0; q < nn; q++)
                if (hypotf(out->a[q].x - cands[i].x, out->a[q].y - cands[i].y) < 0.03f) s -= 5.f;
            if (s > bs) { bs = s; b = i; }
        }
        if (b < 0) break;
        usedc[b] = 1;
        const vr_cand_t *c = &cands[b];
        if (c->x < f->tx0 || c->x > f->tx1 || c->y < f->ty0 || c->y > f->ty1) continue;
        vr_attempt_t *a = &out->a[nn++];
        a->tool = c->tool; a->nudge_first = 0;
        a->x = clampf(c->x, x0, x1); a->y = clampf(c->y, y0, y1);
        a->z = clampf(c->z, f->zfloor + 0.002f, f->zfloor + 0.29f);
        if (c->tool == VS_FINGERS) {
            a->yaw = c->yaw; a->open = clampf(c->open, 0.01f, VS_F_MAXOPEN); a->dwell_ms = 500; a->approach_speed = 0.25f;
        } else { a->dwell_ms = 1200; a->approach_speed = 0.12f; a->press_mm = 8.f; }
    }
    if (nn == 0) {
        vr_attempt_t *a = &out->a[nn++];
        a->tool = VS_FINGERS; a->nudge_first = 1; a->dwell_ms = 500;
        a->x = clampf(hx, x0, x1); a->y = clampf(hy, y0, y1); a->z = clampf(hz, f->zfloor + 0.002f, f->zfloor + 0.29f);
        a->yaw = 0; a->open = 0.08f; a->approach_speed = 0.25f; a->press_mm = 0;
    }
    out->n = nn;
    strncpy(out->note, "polybag: fingers on bunch, flat suction", 63);
    return nn;
}
