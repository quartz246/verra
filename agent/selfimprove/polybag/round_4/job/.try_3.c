/* polybag_v6 - crumpled, porous polybags (200x150x<=50 mm, 0.3 kg). Built on v5.
 * Field (v5): fingers held ~47/53, suction ~12/57, and the suction series kept hitting the SAME bag (line 59: 6
 * misses within 10 cm, line 31 likewise): a bag that does not seal (porous / wrinkled) keeps not sealing. So:
 * suction tries (and the built-in fill) spread over different bags (a bag apart), stricter wrinkle limit, full
 * vacuum settle. v6 trials: more than v5's nudges per line ends lines; stirring after fingers did not pay. */
#include "verra_skill.h"
#include <math.h>
#include <string.h>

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
    a->tool = (uint8_t)tool; a->x = x; a->y = y; a->z = z;
    if (tool == VS_FINGERS) { a->yaw = yaw; a->open = open; a->dwell_ms = 500; a->approach_speed = 0.25f; a->press_mm = 0; }
    else { a->yaw = 0; a->open = 0; a->dwell_ms = 1500; a->approach_speed = 0.12f; a->press_mm = 8.f; }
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
                float s = 2.f + 3.f * (zc - f->zfloor) + 4.f * (zc - z) + 1.5f * fminf(L, 0.2f) - 2.f * w;
                cand_t k = { s, cx, cy, z, yaw, op, VS_FINGERS };
                push(F, &nf, 48, k);
            }
        }
    /* built-in finger pairs, re-checked: fallback only (held ~45% in the field) */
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
    /* suction: smooth flat spots far from the patch edge, on high bags */
    for (int i = 0; i < ncand + 600; i++) {
        float x, y, sc = 0;
        if (i < ncand) { if (cands[i].tool != VS_SUCTION) continue; x = cands[i].x; y = cands[i].y; sc = cands[i].score; }
        else { int k = i - ncand; x = x0 + (k % 30) * (x1 - x0) / 29.f; y = y0 + (k / 30) * (y1 - y0) / 19.f; }
        if (x < x0 || x > x1 || y < y0 || y > y1) continue;
        float zt = vs_cup_z(f, x, y);
        if (zt < f->zfloor + 0.008f) continue;
        float r = vs_rough_mm(f, x, y), sl = vs_slope_deg(f, x, y), e = vs_edge_dist(f, x, y);
        if (r > 3.0f || sl > 15.f || e < 0.025f) continue;
        cand_t k = { 0.5f * sc + 10.f * e - 0.15f * r - 0.02f * sl + 2.f * (zt - f->zfloor), x, y, zt, 0, 0, VS_SUCTION };
        push(S, &ns, 32, k);
    }
    /* centre of mass: prefer the middle of a patch the size of a whole bag (not a covered corner) */
    for (int i = 0; i < ns; i++) {
        vs_patch_t p;
        if (!vs_patch(f, S[i].x, S[i].y, &p)) { S[i].s -= 5.f; continue; }
        S[i].s -= 4.f * hypotf(S[i].x - p.cx, S[i].y - p.cy);
    }
    /* after a nudge with no bunched bag in reach: stir again (no try spent) rather than run long suction
     * series on flat bags; at most 2 extra stirs per line (count in f->state, reset on a line's first plan) */
    int own = 0;
    for (int i = 0; i < nf; i++) if (F[i].s >= 2.f) own++;
    int restir = 0;
    if (f->pass == 0) f->state[0] = 0;
    else if (own == 0 && f->state[0] < 2) { f->state[0]++; restir = 1; }

    /* pick: fingers (up to 4 before a nudge, 3 after), then (after a nudge) up to 2 suction, spread apart */
    int nn = 0;
    for (int pass = 0; pass < 2; pass++) {
        cand_t *L = pass ? S : F; int n = pass ? ns : nf, want = pass ? (f->pass ? 2 : 0) : 3;
        for (int t = 0; t < want && nn < VS_MAX_ATTEMPTS; t++) {
            int b = -1; float bs = -1e9f;
            for (int i = 0; i < n; i++) {
                float s = L[i].s;
                for (int q = 0; q < nn; q++)            /* suction: another bag (~a bag apart) */
                    if (hypotf(out->a[q].x - L[i].x, out->a[q].y - L[i].y) < (pass ? 0.11f : 0.05f)) s -= 5.f;
                if (s > bs) { bs = s; b = i; }
            }
            if (b < 0 || bs < -2.f) break;
            fill(&out->a[nn++], L[b].tool, clampf(L[b].x, x0, x1), clampf(L[b].y, y0, y1),
                 clampf(L[b].z, f->zfloor + 0.002f, zcap), L[b].yaw, L[b].open);
            L[b].s = -1e9f;
        }
    }
    /* first plan: then stir (the rest is re-planned on the new frame). after a nudge: safety net with the
     * built-in's own candidates, reachable only, spread apart */
    int usedc[VS_MAX_CANDS] = {0}, nlim = f->pass ? VS_MAX_ATTEMPTS : nn + 1, nn0 = nn;
    while (nn < nlim) {
        int b = -1; float bs = -1e9f;
        for (int i = 0; i < ncand; i++) {
            const vr_cand_t *c = &cands[i];
            if (usedc[i] || c->x < x0 || c->x > x1 || c->y < y0 || c->y > y1) continue;
            float s = c->score - (c->z > zcap ? 10.f : 0.f);
            for (int q = 0; q < nn; q++)
                if (hypotf(out->a[q].x - c->x, out->a[q].y - c->y) < 0.09f) s -= 5.f;
            if (s > bs) { bs = s; b = i; }
        }
        if (b < 0) break;
        usedc[b] = 1;
        const vr_cand_t *c = &cands[b];
        vr_attempt_t *a = &out->a[nn++];
        fill(a, c->tool == VS_FINGERS ? VS_FINGERS : VS_SUCTION, c->x, c->y, clampf(c->z, f->zfloor + 0.002f, zcap),
             c->yaw, clampf(c->open, 0.01f, VS_F_MAXOPEN));
        a->nudge_first = (uint8_t)(f->pass == 0);
    }
    /* no built-in candidate to carry the nudge (or nothing at all): stir at the highest point */
    if (nn == 0 || (f->pass == 0 && nn == nn0 && nn < VS_MAX_ATTEMPTS)) {
        vr_attempt_t *a = &out->a[nn++];
        fill(a, VS_FINGERS, clampf(hx, x0, x1), clampf(hy, y0, y1), clampf(hz - 0.03f, f->zfloor + 0.002f, zcap), 0, 0.08f);
        a->nudge_first = (uint8_t)(f->pass == 0);
    }
    if (restir && nn > 0) out->a[0].nudge_first = 1;
    out->n = nn;
    strncpy(out->note, "polybag v5: own-scan fingers first, smooth centred suction", 63);
    return nn;
}
