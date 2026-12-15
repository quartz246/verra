/* polybag_v7 - crumpled, porous polybags (200x150x<=50 mm, 0.3 kg). Built on v6. Field (v6): own fingers ~36/41,
 * built-in fingers 8/11, suction ~20/50 (flat bags on the floor ~8/29); extra tries = suction runs on near-empty
 * totes, and an unchanged tote is re-imaged when a plan runs out (line 22 tried one spot twice). v7: suction at the
 * bag centre / smoothest spot, built-in fingers before suction, no repeat of a missed spot, built-in suction last */
#include "../../../common/verra_skill.h"
#include <math.h>
#include <string.h>
typedef struct { float s, x, y, z, yaw, open; int tool; } cand_t;
typedef struct { float x0, x1, y0, y1, zcap, hz, fx[8], fy[8]; int nfail; } box_t;
static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

/* finger grasp centred (x,y) across yaw opened to `open`; returns tip z or -1 if it does not fit */
static float finger_fit(const vr_frame_t *f, float x, float y, float yaw, float open, float ztop)
{
    float c = cosf(yaw), s = sinf(yaw), d = 0.5f * open + 0.5f * VS_F_T;
    float a = vs_finger_floor(f, x + c * d, y + s * d, yaw), b = vs_finger_floor(f, x - c * d, y - s * d, yaw);
    float fl = (a > b ? a : b) + 0.004f, z = fmaxf(fmaxf(ztop - 0.030f, fl), f->zfloor + 0.004f);
    return (ztop - z < 0.012f) ? -1.f : z;      /* -1: not enough of the bag between the fingers */
}
static void push(cand_t *L, int *n, int cap, cand_t c)
{
    int w = 0;
    if (*n < cap) { L[(*n)++] = c; return; }
    for (int i = 1; i < cap; i++) if (L[i].s < L[w].s) w = i;
    if (c.s > L[w].s) L[w] = c;
}
/* penalty for (x,y) near an attempt already in the plan (radius sp) or a spot missed earlier (radius sf) */
static float near(const vr_plan_t *o, int nn, const box_t *B, float x, float y, float sp, float pp, float sf)
{
    float p = 0;
    for (int q = 0; q < nn; q++) if (hypotf(o->a[q].x - x, o->a[q].y - y) < sp) p += pp;
    for (int q = 0; q < B->nfail; q++) if (hypotf(B->fx[q] - x, B->fy[q] - y) < sf) p += 9.f;
    return p;
}
/* narrow (bunched) sections of high bags, centred along and across the jaw. strict: v5's scan (auto drop).
 * relaxed: coarser, fixed 12 mm drop (a bag on other bags), scored < 2 so the re-stir rule still applies */
static void scan(const vr_frame_t *f, const box_t *B, int strict, cand_t *F, int *nf)
{
    float st = strict ? 0.02f : 0.03f, dr = strict ? 0.f : 0.012f, wmax = strict ? 0.094f : 0.098f;
    for (float y = B->y0; y <= B->y1; y += st)
        for (float x = B->x0; x <= B->x1; x += st) {
            float zt = vs_z(f, x, y);
            if (zt < f->zfloor + 0.015f || zt < B->hz - (strict ? 0.10f : 0.14f)) continue;
            for (int q = 0; q < 8; q++) {
                float yaw = q * 0.3927f, px, py, cx, cy;
                float L = vs_width(f, x, y, yaw + 1.5708f, dr, &px, &py);   /* length along the jaw */
                if (L < (strict ? 0.04f : 0.035f)) continue;
                float w = vs_width(f, px, py, yaw, dr, &cx, &cy);           /* width across the jaw */
                if (w < 0.025f || w > wmax) continue;
                if (cx < B->x0 || cx > B->x1 || cy < B->y0 || cy > B->y1) continue;
                float zc = vs_z(f, cx, cy), op = clampf(w + (strict ? 0.016f : 0.014f), 0.04f, VS_F_MAXOPEN);
                float z = finger_fit(f, cx, cy, yaw, op, zc);
                if (z < 0 || z > B->zcap) continue;                         /* clamped to the ceiling: misses */
                float s = strict ? 2.f + 3.f * (zc - f->zfloor) + 4.f * (zc - z) + 1.5f * fminf(L, 0.2f) - 2.f * w
                                 : 1.2f + 2.f * (zc - z) + fminf(L, 0.2f) - 2.f * w;
                cand_t k = { s, cx, cy, z, yaw, op, VS_FINGERS }; push(F, nf, 48, k);
            }
        }
}
static void fill(vr_attempt_t *a, int tool, float x, float y, float z, float yaw, float open)
{
    a->tool = (uint8_t)tool; a->x = x; a->y = y; a->z = z;
    if (tool == VS_FINGERS) { a->yaw = yaw; a->open = open; a->dwell_ms = 500; a->approach_speed = 0.25f; a->press_mm = 0; }
    else { a->yaw = 0; a->open = 0; a->dwell_ms = 1500; a->approach_speed = 0.12f; a->press_mm = 8.f; }
}
/* best unused built-in candidate (fonly: finger pairs only), spread from the plan; appends it, returns its score */
static float take_cand(const vr_frame_t *f, const vr_cand_t *cands, int ncand, int *used, const box_t *B,
                       vr_plan_t *out, int *nn, int fonly, float sp, float smin)
{
    int b = -1; float bs = -1e9f;
    for (int i = 0; i < ncand; i++) {
        const vr_cand_t *c = &cands[i];
        if (used[i] || c->x < B->x0 || c->x > B->x1 || c->y < B->y0 || c->y > B->y1) continue;
        if (fonly && (c->tool != VS_FINGERS || c->open < 0.02f || c->z > B->zcap)) continue;
        float s = c->score - (c->z > B->zcap ? 10.f : 0.f) + (c->tool == VS_FINGERS ? 1.f : 0.f)
                  - near(out, *nn, B, c->x, c->y, sp, 5.f, fonly ? 0.03f : 0.06f);
        if (s > bs) { bs = s; b = i; }
    }
    if (b < 0 || bs < smin) return -1e9f;
    const vr_cand_t *c = &cands[b]; used[b] = 1;
    fill(&out->a[(*nn)++], c->tool == VS_FINGERS ? VS_FINGERS : VS_SUCTION, c->x, c->y,
         clampf(c->z, f->zfloor + 0.002f, B->zcap), c->yaw, clampf(c->open, 0.01f, VS_F_MAXOPEN));
    return bs;
}
int skill_plan(const vr_frame_t *f, const vr_cand_t *cands, int ncand, vr_plan_t *out)
{
    cand_t F[48], S[32]; int nf = 0, ns = 0, used[VS_MAX_CANDS] = {0};
    float m = 0.012f, zcap = f->zfloor + 0.29f;
    float x0 = f->tx0 + m, x1 = f->tx1 - m, y0 = f->ty0 + m, y1 = f->ty1 - m;
    float hx, hy, hz; vs_highest(f, &hx, &hy, &hz);
    box_t B = { x0, x1, y0, y1, zcap, hz, {0}, {0}, 0 };
    memset(out, 0, sizeof(*out));
    ncand = ncand > VS_MAX_CANDS ? VS_MAX_CANDS : (ncand < 0 ? 0 : ncand);
    /* misses earlier in this line (log: newest first, relative to the highest point; an unchanged tote is
     * re-imaged after a plan runs out): do not try the same spot again */
    for (int i = 0; i < f->nlog && B.nfail < 8 && f->pass && !f->log[i].held; i++) {
        B.fx[B.nfail] = hx + f->log[i].dx; B.fy[B.nfail++] = hy + f->log[i].dy;
    }
    scan(f, &B, 1, F, &nf);
    if (nf < 2) scan(f, &B, 0, F, &nf);
    for (int i = 0; i < ncand; i++) {             /* built-in finger pairs, re-checked: fallback only */
        const vr_cand_t *c = &cands[i];
        if (c->tool != VS_FINGERS || c->open < 0.02f || c->x < x0 || c->x > x1 || c->y < y0 || c->y > y1) continue;
        float zt = vs_z(f, c->x, c->y), op = clampf(c->open, 0.03f, VS_F_MAXOPEN), z = finger_fit(f, c->x, c->y, c->yaw, op, zt);
        if (z < 0 || z > zcap) continue;
        cand_t k = { 0.5f * c->score + 2.f * (zt - f->zfloor), c->x, c->y, z, c->yaw, op, VS_FINGERS }; push(F, &nf, 48, k);
    }
    /* suction: smooth flat spots on raised bags, close to the bag's centre (its centre of mass: a porous bag barely
     * seals, so no lever). centre = midpoint across x, then across y; merged bags (too wide): patch centroid */
    for (int i = 0; i < ncand + 600; i++) {
        float x, y, sc = 0;
        if (i < ncand) { if (cands[i].tool != VS_SUCTION) continue; x = cands[i].x; y = cands[i].y; sc = cands[i].score; }
        else { int k = i - ncand; x = x0 + (k % 30) * (x1 - x0) / 29.f; y = y0 + (k / 30) * (y1 - y0) / 19.f; }
        if (x < x0 || x > x1 || y < y0 || y > y1) continue;
        float zt = vs_cup_z(f, x, y);
        if (zt < f->zfloor + 0.008f) continue;
        float r = vs_rough_mm(f, x, y), sl = vs_slope_deg(f, x, y), e = vs_edge_dist(f, x, y);
        if (r > 3.5f || sl > 18.f || e < 0.025f) continue;
        vs_patch_t p; float cx, cy, cx2 = x, cy2 = y, dc;
        float wx = vs_width(f, x, y, 0.f, 0.f, &cx, &cy), wy = wx > 0 ? vs_width(f, cx, cy, 1.5708f, 0.f, &cx2, &cy2) : -1.f;
        if (wx > 0 && wy > 0 && wx < 0.23f && wy < 0.23f) dc = hypotf(x - cx2, y - cy2);
        else dc = vs_patch(f, x, y, &p) ? hypotf(x - p.cx, y - p.cy) : 0.15f;
        cand_t k = { 0.5f * sc + 8.f * fminf(e, 0.06f) - 0.5f * r - 0.03f * sl + 2.f * (zt - f->zfloor)
                     + (zt > f->zfloor + 0.025f ? 1.f : 0.f) - 10.f * dc, x, y, zt, 0, 0, VS_SUCTION };
        push(S, &ns, 32, k);
    }
    /* after a nudge with no bunched bag in reach: stir again (no try spent), at most 3 extra stirs per line
     * (the last one usually follows the short plan running out) */
    int own = 0, restir = 0, carry = (f->pass == 0), nn = 0;
    for (int i = 0; i < nf; i++) if (F[i].s >= 2.f) own++;
    if (f->pass == 0) f->state[0] = f->state[2] = 0;
    if (f->pass && own == 0 && f->state[0] < 3) { f->state[0]++; restir = 1; }
    int shortp = f->pass && !restir && !f->state[2] && B.nfail < 3;
    /* pick: 3 fingers; after a nudge also 2 built-in finger pairs (held 8/11 on near-empty totes), then one
     * suction try per distinct bag */
    for (int pass = 0; pass < 3; pass++) {
        if (pass == 1) {
            for (int t = 0; t < 2 && f->pass && nn < VS_MAX_ATTEMPTS; t++)
                if (take_cand(f, cands, ncand, used, &B, out, &nn, 1, 0.05f, -2.f) < -1e8f) break;
            continue;
        }
        cand_t *L = pass ? S : F; int n = pass ? ns : nf, want = pass ? (f->pass ? (shortp ? 2 : VS_MAX_ATTEMPTS) : 0) : 3;
        for (int t = 0; t < want && nn < VS_MAX_ATTEMPTS; t++) {
            int b = -1; float bs = -1e9f;
            for (int i = 0; i < n; i++) {
                float s = L[i].s - near(out, nn, &B, L[i].x, L[i].y, pass ? 0.10f : 0.05f, pass ? 9.f : 5.f,
                                        pass ? 0.06f : 0.03f);
                if (s > bs) { bs = s; b = i; }
            }
            if (b < 0 || bs < (pass ? -4.f : -2.f)) break;
            fill(&out->a[nn++], L[b].tool, clampf(L[b].x, x0, x1), clampf(L[b].y, y0, y1),
                 clampf(L[b].z, f->zfloor + 0.002f, zcap), L[b].yaw, L[b].open);
            L[b].s = -1e9f;
        }
    }
    /* first plan: one built-in attempt carries the stir. after a nudge, once per line: no built-in fill (a plan
     * that runs out gets a fresh frame: -14..-15% tries in gates 2 and 4); every later plan: the built-in safety
     * net fills it (several short plans per line left 3-4 lines unfinished: a second run-out ends the line) */
    if (shortp) f->state[2] = 1;                             /* at most one short plan per line */
    int nlim = carry ? nn + 1 : (shortp ? (nn < 2 ? 2 : nn) : VS_MAX_ATTEMPTS), nn0 = nn;
    while (nn < nlim && nn < VS_MAX_ATTEMPTS) {
        if (take_cand(f, cands, ncand, used, &B, out, &nn, 0, 0.09f, -1e8f) < -1e8f) break;
        out->a[nn - 1].nudge_first = (uint8_t)carry;
    }
    if (nn == 0 || (carry && nn == nn0 && nn < VS_MAX_ATTEMPTS)) {   /* nothing to carry the stir */
        vr_attempt_t *a = &out->a[nn++];
        fill(a, VS_FINGERS, clampf(hx, x0, x1), clampf(hy, y0, y1), clampf(hz - 0.03f, f->zfloor + 0.002f, zcap), 0, 0.08f);
        a->nudge_first = (uint8_t)carry;
    }
    if (restir && nn > 0) out->a[0].nudge_first = 1;
    out->n = nn;
    strncpy(out->note, "polybag v7: fingers, suction at bag centre, skip missed spots", 63);
    return nn;
}
