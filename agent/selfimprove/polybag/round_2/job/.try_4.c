/* polybag_v4 - crumpled, porous polybags (200x150x<=50 mm, 0.3 kg).
 * Field: fingers hold ~70% at reachable heights; bags pile above the fence ceiling (zfloor+0.30) and grasps
 * clamped there held 2/14. Suction holds ~28% on wrinkled porous film and long suction runs made the 6-10 try
 * lines. So: reachable grasps only, fingers first, one suction try, then stir; full list after the nudge. */
#include "verra_skill.h"
#include <math.h>
#include <string.h>

typedef struct { float s, x, y, z, yaw, open; int tool; } cand_t;

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

/* finger grasp centred (x,y) across yaw opened to `open`; returns tip z or -1 if it does not fit / not reachable */
static float finger_fit(const vr_frame_t *f, float x, float y, float yaw, float open, float ztop)
{
    float c = cosf(yaw), s = sinf(yaw), d = 0.5f * open + 0.5f * VS_F_T;
    float a = vs_finger_floor(f, x + c * d, y + s * d, yaw);
    float b = vs_finger_floor(f, x - c * d, y - s * d, yaw);
    float fl = (a > b ? a : b) + 0.004f;
    float z = ztop - 0.030f;
    if (z < fl) z = fl;
    if (z < f->zfloor + 0.004f) z = f->zfloor + 0.004f;
    if (z > f->zfloor + 0.285f) return -1.f;     /* above the fence ceiling: would be clamped into the pile */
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
    float m = 0.012f, zcap = f->zfloor + 0.285f;
    float x0 = f->tx0 + m, x1 = f->tx1 - m, y0 = f->ty0 + m, y1 = f->ty1 - m;
    float hx, hy, hz; vs_highest(f, &hx, &hy, &hz);
    memset(out, 0, sizeof(*out));
    if (ncand > VS_MAX_CANDS) ncand = VS_MAX_CANDS;

    /* built-in finger pairs, re-checked */
    for (int i = 0; i < ncand; i++) {
        const vr_cand_t *c = &cands[i];
        if (c->tool != VS_FINGERS || c->open < 0.02f) continue;
        if (c->x < x0 || c->x > x1 || c->y < y0 || c->y > y1) continue;
        float zt = vs_z(f, c->x, c->y), op = clampf(c->open, 0.04f, VS_F_MAXOPEN);
        float z = finger_fit(f, c->x, c->y, c->yaw, op, zt);
        if (z < 0) continue;
        cand_t k = { 1.0f + c->score + 2.f * (zt - f->zfloor), c->x, c->y, z, c->yaw, op, VS_FINGERS };
        push(F, &nf, 48, k);
    }
    /* own scan: narrow (bunched) sections of reachable bags */
    for (float y = y0; y <= y1; y += 0.02f)
        for (float x = x0; x <= x1; x += 0.02f) {
            float zt = vs_z(f, x, y);
            if (zt < f->zfloor + 0.015f || zt > zcap + 0.045f) continue;
            for (int q = 0; q < 8; q++) {
                float yaw = q * 0.3927f, px, py, cx, cy;
                float L = vs_width(f, x, y, yaw + 1.5708f, 0, &px, &py);   /* length along the jaw */
                if (L < 0.04f) continue;
                float w = vs_width(f, px, py, yaw, 0, &cx, &cy);           /* width across the jaw */
                if (w < 0.03f || w > 0.094f) continue;
                if (cx < x0 || cx > x1 || cy < y0 || cy > y1) continue;
                float zc = vs_z(f, cx, cy), op = clampf(w + 0.016f, 0.045f, VS_F_MAXOPEN);
                float z = finger_fit(f, cx, cy, yaw, op, zc);
                if (z < 0) continue;
                float s = 2.f * (zc - f->zfloor) + 4.f * fminf(zc - z, 0.03f) + 1.5f * fminf(L, 0.2f) - 2.f * w;
                cand_t k = { s, cx, cy, z, yaw, op, VS_FINGERS };
                push(F, &nf, 48, k);
            }
        }
    /* suction: flat smooth reachable spots, far from the patch edge (near the bag's middle) */
    for (int i = 0; i < ncand + 400; i++) {
        float x, y, sc = 0;
        if (i < ncand) { if (cands[i].tool != VS_SUCTION) continue; x = cands[i].x; y = cands[i].y; sc = cands[i].score; }
        else { int k = i - ncand; x = x0 + (k % 25) * (x1 - x0) / 24.f; y = y0 + (k / 25) * (y1 - y0) / 15.f; }
        if (x < x0 || x > x1 || y < y0 || y > y1) continue;
        float zt = vs_cup_z(f, x, y);
        if (zt < f->zfloor + 0.008f || zt > zcap) continue;
        float r = vs_rough_mm(f, x, y), sl = vs_slope_deg(f, x, y), e = vs_edge_dist(f, x, y);
        if (r > 3.5f || sl > 18.f || e < 0.025f) continue;
        vs_patch_t p; float dc = 0.05f;                     /* distance to the bag's (patch) centre of mass */
        if (vs_patch(f, x, y, &p)) dc = hypotf(p.cx - x, p.cy - y);
        cand_t k = { 0.5f * sc + 10.f * e - 0.15f * r - 0.02f * sl + 2.f * (zt - f->zfloor) - 15.f * dc,
                     x, y, zt, 0, 0, VS_SUCTION };
        push(S, &ns, 32, k);
    }

    /* pick: up to 3 fingers then suction (1 before the nudge, 2 after), spread apart */
    int nn = 0;
    for (int pass = 0; pass < 2; pass++) {
        cand_t *L = pass ? S : F; int n = pass ? ns : nf, want = pass ? (f->pass ? 2 : 1) : 3;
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
            a->z = clampf(L[b].z, f->zfloor + 0.002f, zcap);
            if (a->tool == VS_FINGERS) {
                a->yaw = L[b].yaw; a->open = L[b].open; a->dwell_ms = 500; a->approach_speed = 0.25f;
            } else {
                a->dwell_ms = 1200; a->approach_speed = 0.12f; a->press_mm = 8.f;
            }
            L[b].s = -1e9f;
        }
    }
    /* first plan: then stir (bunches flat bags up for the fingers; the rest is re-planned on the new frame).
     * after a nudge: safety net with the built-in's own candidates, reachable first, spread apart */
    int usedc[VS_MAX_CANDS] = {0}, nlim = f->pass ? VS_MAX_ATTEMPTS : nn + 1, nn0 = nn;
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
        vr_attempt_t *a = &out->a[nn++];
        a->tool = c->tool; a->nudge_first = (uint8_t)(f->pass == 0); a->x = c->x; a->y = c->y;
        a->z = clampf(c->z, f->zfloor + 0.002f, zcap);
        if (c->tool == VS_FINGERS) {
            a->yaw = c->yaw; a->open = clampf(c->open, 0.01f, VS_F_MAXOPEN); a->dwell_ms = 500; a->approach_speed = 0.25f;
        } else { a->dwell_ms = 1200; a->approach_speed = 0.12f; a->press_mm = 8.f; }
    }
    /* no built-in candidate to carry the nudge (or nothing at all): stir at the highest point */
    if (nn == 0 || (f->pass == 0 && nn == nn0 && nn < VS_MAX_ATTEMPTS)) {
        vr_attempt_t *a = &out->a[nn++];
        a->tool = VS_FINGERS; a->nudge_first = (uint8_t)(f->pass == 0); a->dwell_ms = 500;
        a->x = clampf(hx, x0, x1); a->y = clampf(hy, y0, y1); a->z = clampf(hz - 0.03f, f->zfloor + 0.002f, zcap);
        a->yaw = 0; a->open = 0.08f; a->approach_speed = 0.25f;
    }
    out->n = nn;
    strncpy(out->note, "polybag v4: reachable fingers, flat suction", 63);
    return nn;
}
