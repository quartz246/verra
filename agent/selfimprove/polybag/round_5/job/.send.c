/* polybag_v7 - crumpled, porous polybags (200x150x<=50 mm, 0.3 kg). Built on v6.
 * Field (v6): fingers 46/54, suction 14/39. A first-frame stir carried by a later attempt ran that (built-in
 * suction) attempt on the stale frame: 5/5 missed. v7: no stale carrier after own tries; suction aimed at the
 * bag's middle (centre of mass), pressed deeper, spread over different bags. */
#include "../../../common/verra_skill.h"
#include <math.h>
#include <string.h>

typedef struct { float s, x, y, z, yaw, open; int tool; } cand_t;
typedef struct { float x0, x1, y0, y1, zcap, hz; } box_t;

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

/* finger grasp centred (x,y) across yaw opened to `open`; returns tip z or -1 if it does not fit */
static float finger_fit(const vr_frame_t *f, float x, float y, float yaw, float open, float ztop)
{
    float c = cosf(yaw), s = sinf(yaw), d = 0.5f * open + 0.5f * VS_F_T;
    float a = vs_finger_floor(f, x + c * d, y + s * d, yaw), b = vs_finger_floor(f, x - c * d, y - s * d, yaw);
    float fl = (a > b ? a : b) + 0.004f, z = ztop - 0.030f;
    if (z < fl) z = fl;
    if (z < f->zfloor + 0.004f) z = f->zfloor + 0.004f;
    return (ztop - z < 0.012f) ? -1.f : z;      /* not enough of the bag between the fingers */
}

static void push(cand_t *L, int *n, int cap, cand_t c)
{
    if (*n < cap) { L[(*n)++] = c; return; }
    int w = 0; for (int i = 1; i < cap; i++) if (L[i].s < L[w].s) w = i;
    if (c.s > L[w].s) L[w] = c;
}

/* narrow (bunched) sections of high bags, centred along and across the jaw. strict: auto drop.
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
                cand_t k = { s, cx, cy, z, yaw, op, VS_FINGERS };
                push(F, nf, 48, k);
            }
        }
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
    box_t B = { x0, x1, y0, y1, zcap, hz };
    memset(out, 0, sizeof(*out));
    ncand = ncand > VS_MAX_CANDS ? VS_MAX_CANDS : (ncand < 0 ? 0 : ncand);
    scan(f, &B, 1, F, &nf);
    if (nf < 2) scan(f, &B, 0, F, &nf);
    for (int i = 0; i < ncand; i++) {         /* built-in finger pairs, re-checked: fallback only */
        const vr_cand_t *c = &cands[i];
        if (c->tool != VS_FINGERS || c->open < 0.02f) continue;
        if (c->x < x0 || c->x > x1 || c->y < y0 || c->y > y1) continue;
        float zt = vs_z(f, c->x, c->y), op = clampf(c->open, 0.03f, VS_F_MAXOPEN);
        float z = finger_fit(f, c->x, c->y, c->yaw, op, zt);
        if (z < 0 || z > zcap) continue;
        cand_t k = { 0.5f * c->score + 2.f * (zt - f->zfloor), c->x, c->y, z, c->yaw, op, VS_FINGERS };
        push(F, &nf, 48, k);
    }
    /* suction: smooth flat spots far from the patch edge, on high bags, near the middle of the bag */
    for (int i = 0; i < ncand + 600; i++) {
        float x, y, sc = 0;
        if (i < ncand) { if (cands[i].tool != VS_SUCTION) continue; x = cands[i].x; y = cands[i].y; sc = cands[i].score; }
        else { int k = i - ncand; x = x0 + (k % 30) * (x1 - x0) / 29.f; y = y0 + (k / 30) * (y1 - y0) / 19.f; }
        if (x < x0 || x > x1 || y < y0 || y > y1) continue;
        float zt = vs_cup_z(f, x, y);
        if (zt < f->zfloor + 0.008f) continue;
        float r = vs_rough_mm(f, x, y), sl = vs_slope_deg(f, x, y), e = vs_edge_dist(f, x, y);
        if (r > 3.5f || sl > 18.f || e < 0.025f) continue;
        cand_t k = { 0.5f * sc + 10.f * e - 0.15f * r - 0.02f * sl + 2.f * (zt - f->zfloor), x, y, zt, 0, 0, VS_SUCTION };
        vs_patch_t p;                             /* one bag's top: aim at its middle (CoM) */
        if (!vs_patch(f, x, y, &p)) k.s -= 5.f;
        else k.s -= (p.area_m2 < 0.045f ? 10.f : 4.f) * hypotf(x - p.cx, y - p.cy);
        push(S, &ns, 32, k);
    }
    /* after a nudge with no bunched bag in reach: stir again (no try spent), at most 8 extra stirs per line */
    int own = 0, restir = 0;
    for (int i = 0; i < nf; i++) if (F[i].s >= 2.f) own++;
    if (f->pass == 0) f->state[0] = 0;
    else if (own == 0 && f->state[0] < 8) { f->state[0]++; restir = 1; }
    int nn = 0;                               /* 3 fingers, then (after a nudge) 2 suction on other bags */
    for (int pass = 0; pass < 2; pass++) {
        cand_t *L = pass ? S : F; int n = pass ? ns : nf, want = pass ? (f->pass ? 2 : 0) : 3;
        for (int t = 0; t < want && nn < VS_MAX_ATTEMPTS; t++) {
            int b = -1; float bs = -1e9f;
            for (int i = 0; i < n; i++) {
                float s = L[i].s;
                if (!pass && f->pass == 0 && s < 2.f) continue;   /* first frame: only sure grasps, else stir free */
                for (int q = 0; q < nn; q++)
                    if (hypotf(out->a[q].x - L[i].x, out->a[q].y - L[i].y) < (pass ? 0.11f : 0.05f)) s -= 5.f;
                if (s > bs) { bs = s; b = i; }
            }
            if (b < 0 || bs < -2.f) break;
            fill(&out->a[nn++], L[b].tool, clampf(L[b].x, x0, x1), clampf(L[b].y, y0, y1),
                 clampf(L[b].z, f->zfloor + 0.002f, zcap), L[b].yaw, L[b].open);
            L[b].s = -1e9f;
        }
    }
    /* first plan: then stir. The stir's carrier is tried too (5/5 built-in suction carriers missed), so carry
     * it on our own best remaining candidate. after a nudge: built-in candidates, spread apart */
    int usedc[VS_MAX_CANDS] = {0}, nlim = f->pass ? VS_MAX_ATTEMPTS : nn + 1, bt = -1, bi = -1; float bs = -3.f;
    for (int t = 0; f->pass == 0 && nn > 0 && nn < VS_MAX_ATTEMPTS && t < 2; t++)
        for (int i = 0; i < (t ? ns : nf); i++) {
            cand_t *k = t ? &S[i] : &F[i]; float s = k->s - (t ? 1.f : 0.f);
            for (int q = 0; q < nn; q++)
                if (hypotf(out->a[q].x - k->x, out->a[q].y - k->y) < (t ? 0.11f : 0.05f)) s -= 5.f;
            if (s > bs) { bs = s; bt = t; bi = i; }
        }
    if (bt >= 0) {
        cand_t *k = bt ? &S[bi] : &F[bi];
        fill(&out->a[nn], k->tool, clampf(k->x, x0, x1), clampf(k->y, y0, y1), clampf(k->z, f->zfloor + 0.002f, zcap), k->yaw, k->open);
        out->a[nn++].nudge_first = 1;
    }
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
        usedc[b] = 1; const vr_cand_t *c = &cands[b]; vr_attempt_t *a = &out->a[nn++];
        fill(a, c->tool == VS_FINGERS ? VS_FINGERS : VS_SUCTION, c->x, c->y, clampf(c->z, f->zfloor + 0.002f, zcap),
             c->yaw, clampf(c->open, 0.01f, VS_F_MAXOPEN));
        a->nudge_first = (uint8_t)(f->pass == 0);
    }
    if (nn == 0 || (f->pass == 0 && !out->a[nn - 1].nudge_first && nn < VS_MAX_ATTEMPTS)) {  /* stir carrier */
        vr_attempt_t *a = &out->a[nn++];
        fill(a, VS_FINGERS, clampf(hx, x0, x1), clampf(hy, y0, y1), clampf(hz - 0.03f, f->zfloor + 0.002f, zcap), 0, 0.08f);
        a->nudge_first = (uint8_t)(f->pass == 0);
    }
    if (restir && nn > 0) out->a[0].nudge_first = 1;
    out->n = nn;
    strncpy(out->note, "polybag v7: sure fingers or stir, 8 re-stirs", 63);
    return nn;
}
