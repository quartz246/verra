/* lean_panel_v4 - from v3. Field: most extra tries were post-stir plans of 6 weak tries (built-in cups on the tote
 * floor or on steep faces, a panel flush on the wall) that all missed. v4: no cup on the floor/steep faces; after a
 * stir try only good grips, then stir again (state[0] counts stirs per line) instead of burning weak tries. */
#include "verra_skill.h"
#include <math.h>
#include <string.h>

#define PI_F 3.14159265f
static int inside(const vr_frame_t *f, float x, float y) {
    return x > f->tx0 + 0.004f && x < f->tx1 - 0.004f && y > f->ty0 + 0.004f && y < f->ty1 - 0.004f; }
static int fingers_in(const vr_frame_t *f, float x, float y, float yaw, float open) {
    float r = open / 2.f + VS_F_T, ux = cosf(yaw) * r, uy = sinf(yaw) * r;
    return inside(f, x + ux, y + uy) && inside(f, x - ux, y - uy); }
static void climb(const vr_frame_t *f, float *x, float *y) {
    for (int it = 0; it < 30; it++) {
        float bz = vs_z(f, *x, *y), bx = *x, by = *y;
        for (int k = 0; k < 8; k++) {
            float a = k * PI_F / 4.f, nx = *x + 0.004f * cosf(a), ny = *y + 0.004f * sinf(a);
            if (!inside(f, nx, ny)) continue;
            float z = vs_z(f, nx, ny);
            if (z > bz + 0.0005f) { bz = z; bx = nx; by = ny; } }
        if (bx == *x && by == *y) break;
        *x = bx; *y = by; } }
static float narrow(const vr_frame_t *f, float x, float y, float *yaw) {
    float bw = 1e9f, a0 = 0.f, st = PI_F / 12.f, mx, my;
    for (int k = 0; k < 12; k++) {
        float a = k * st, w = vs_width(f, x, y, a, 0.f, &mx, &my);
        if (w > 0.f && w < bw) { bw = w; a0 = a; } }
    for (int r = 0; r < 2; r++) {
        st *= 0.5f; float b = a0;
        for (int s = -1; s <= 1; s += 2) {
            float a = a0 + s * st, w = vs_width(f, x, y, a, 0.f, &mx, &my);
            if (w > 0.f && w < bw) { bw = w; b = a; } }
        a0 = b; }
    *yaw = a0; return bw < 1e8f ? bw : -1.f; }
/* follow the ridge along (ex,ey); returns distance, *real = 1 if it ended at a drop (true corner) */
static float walk(const vr_frame_t *f, float x, float y, float ex, float ey, float *zend, int *real) {
    float z = vs_z(f, x, y), d = 0.f;
    *real = 0;
    for (int k = 0; k < 90; k++) {
        float bz = -1e9f, bx = x, by = y;
        for (int t = -3; t <= 3; t++) {
            float nx = x + 0.003f * ex - t * 0.002f * ey, ny = y + 0.003f * ey + t * 0.002f * ex;
            if (!inside(f, nx, ny)) continue;
            float zz = vs_z(f, nx, ny);
            if (zz > bz) { bz = zz; bx = nx; by = ny; } }
        if (bz < -1e8f) break;
        if (bz < z - 0.006f || bz < f->zfloor + 0.02f) { *real = 1; break; }
        if (bz > z + 0.006f) break;
        x = bx; y = by; z = bz; d += 0.003f; }
    *zend = z; return d; }
static void add(vr_plan_t *out, int tool, float x, float y, float z, float yaw, float open) {
    for (int q = 0; q < out->n; q++) if (hypotf(out->a[q].x - x, out->a[q].y - y) < 0.03f) return;
    vr_attempt_t *a = &out->a[out->n++];
    memset(a, 0, sizeof *a);
    a->tool = tool; a->x = x; a->y = y; a->z = z; a->yaw = yaw; a->open = open;
    a->dwell_ms = tool == VS_FINGERS ? 400 : 300;
    a->approach_speed = 0.2f; a->press_mm = tool == VS_SUCTION ? 5.f : 0.f; }
typedef struct { float s, x, y, z, yaw, open; int tool; } opt_t;

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    opt_t o[VS_MAX_CANDS + 48]; int no = 0;
    float zmax = f->zfloor + 0.29f, rx[12], ry[12]; int nr = 0, npatch = 0;
    out->n = 0;
    for (int i = 0; i < n && i < VS_MAX_CANDS; i++) {          /* built-in: late fallbacks only */
        if (!inside(f, c[i].x, c[i].y) || c[i].z < f->zfloor || c[i].z > zmax) continue;
        if (c[i].tool == VS_FINGERS) {
            float op = c[i].open > VS_F_MAXOPEN ? VS_F_MAXOPEN : c[i].open;
            float s = 1.5f - 10.f * (op - 0.05f) - (fingers_in(f, c[i].x, c[i].y, c[i].yaw, op) ? 0.f : 0.6f);
            o[no++] = (opt_t){ s, c[i].x, c[i].y, c[i].z, c[i].yaw, op, VS_FINGERS };
        } else {
            float cz = c[i].z;                                 /* no cup on the tote floor or a steep face */
            if (cz < f->zfloor + 0.006f || vs_z(f, c[i].x, c[i].y) < f->zfloor + 0.006f ||
                vs_slope_deg(f, c[i].x, c[i].y) > 18.f) continue;
            o[no++] = (opt_t){ (vs_slope_deg(f, c[i].x, c[i].y) < 12.f ? 0.8f : 0.3f) + 0.1f * c[i].score,
                               c[i].x, c[i].y, cz, 0.f, 0.f, VS_SUCTION }; } }
    for (int i = -1; i < n && i < VS_MAX_CANDS && nr < 12; i++) {
        float x, y, z0;
        if (i < 0) vs_highest(f, &x, &y, &z0); else { x = c[i].x; y = c[i].y; }
        if (!inside(f, x, y)) continue;
        vs_patch_t p;                                          /* flat-lying panel: cup at its centre */
        if (npatch < 3 && vs_slope_deg(f, x, y) < 10.f && ++npatch &&
            vs_patch(f, x, y, &p) && p.area_m2 > 0.030f && p.area_m2 < 0.047f && p.edge_m > 0.060f &&
            p.tilt_deg < 10.f && inside(f, p.cx, p.cy) &&
            vs_slope_deg(f, p.cx, p.cy) < 10.f && vs_rough_mm(f, p.cx, p.cy) < 2.5f &&
            vs_edge_dist(f, p.cx, p.cy) > 0.025f) {
            float cz = vs_cup_z(f, p.cx, p.cy);
            if (cz > f->zfloor && cz < zmax) o[no++] = (opt_t){ 3.3f, p.cx, p.cy, cz, 0.f, 0.f, VS_SUCTION }; }
        climb(f, &x, &y);                                      /* standing panel: its top edge */
        int seen = 0;
        for (int q = 0; q < nr; q++) if (hypotf(rx[q] - x, ry[q] - y) < 0.02f) seen = 1;
        if (seen) continue;
        rx[nr] = x; ry[nr] = y; nr++;
        float yaw, w = narrow(f, x, y, &yaw);
        if (w < 0.006f || w > 0.060f || vs_z(f, x, y) - f->zfloor < 0.03f) continue;
        float ex = -sinf(yaw), ey = cosf(yaw), za, zb; int ra, rb;
        float d1 = walk(f, x, y, ex, ey, &za, &ra), d2 = walk(f, x, y, -ex, -ey, &zb, &rb);
        float L = d1 + d2, s = 0.5f * (d1 - d2), sc = 3.0f;
        if (ra && rb && L > 0.14f && L < 0.27f) {              /* both true corners: tilt correction */
            float hh = L > 0.205f ? 0.085f : 0.12f, sh = sinf(atan2f(za - zb, L)) * hh;
            s += fmaxf(-0.04f, fminf(0.04f, sh)); sc += 0.6f;
        } else if (ra != rb && L < 0.24f) {                    /* one end hidden: half length from the true end */
            float hl = L > 0.17f ? 0.12f : 0.10f;
            s = ra ? d1 - hl : hl - d2; sc += 0.2f;
        }
        float cx = x + s * ex, cy = y + s * ey, mx, my;
        if (!inside(f, cx, cy)) continue;
        for (int it = 0; it < 8; it++) {                       /* back onto the ridge, across the edge only */
            float bz = vs_z(f, cx, cy), q = 0.f;
            for (int sg = -1; sg <= 1; sg += 2)
                if (vs_z(f, cx - sg * 0.002f * ey, cy + sg * 0.002f * ex) > bz + 0.0005f) q = sg;
            cx -= q * 0.002f * ey; cy += q * 0.002f * ex; }
        float y2, w2 = narrow(f, cx, cy, &y2);
        if (w2 < 0.006f || w2 > 0.060f) continue;
        if (vs_width(f, cx, cy, y2, 0.f, &mx, &my) > 0.f && inside(f, mx, my)) { cx = mx; cy = my; }
        w = w2; yaw = y2;
        float top = vs_z(f, cx, cy);
        if (top - f->zfloor < 0.03f) continue;
        float open = fminf(VS_F_MAXOPEN, fmaxf(0.045f, w + 0.035f));
        if (!fingers_in(f, cx, cy, yaw, open)) continue;
        float ux = cosf(yaw), uy = sinf(yaw), r = open / 2.f + VS_F_T / 2.f;
        float f1 = vs_finger_floor(f, cx + r * ux, cy + r * uy, yaw);
        float f2 = vs_finger_floor(f, cx - r * ux, cy - r * uy, yaw);
        float z = top - 0.022f, fl = f1 > f2 ? f1 : f2;
        if (fl > z - 0.003f) z = fl + 0.003f;
        if (z > top - 0.010f || z < f->zfloor + 0.005f || z > zmax) continue;
        float clr = fminf(0.08f, top - fl), wa = vs_width(f, cx, cy, yaw, 0.008f, &mx, &my);
        float wb = vs_width(f, cx, cy, yaw, 0.028f, &mx, &my);  /* ridge widening with depth = lean (or 2 panels) */
        float lean = wa > 0.f && wb > 0.f ? atanf(fmaxf(0.f, wb - wa) / 0.020f) * 57.3f : 20.f;
        yaw = fmodf(yaw + 4.f * PI_F, PI_F);
        o[no++] = (opt_t){ sc + 2.f * clr + (top - f->zfloor) - 0.05f * fmaxf(0.f, lean - 10.f), cx, cy, z, yaw, open, VS_FINGERS };
        for (int sg = -1; sg <= 1; sg += 2) {                  /* late fallbacks: a bit along the same edge */
            float ox = cx + sg * 0.035f * ex, oy = cy + sg * 0.035f * ey, oz = vs_z(f, ox, oy) - (top - z);
            if (inside(f, ox, oy) && fingers_in(f, ox, oy, yaw, open) && oz > f->zfloor + 0.03f && oz < zmax)
                o[no++] = (opt_t){ 0.7f + clr, ox, oy, oz, yaw, open, VS_FINGERS }; } }
    int used[VS_MAX_CANDS + 48] = {0}, ng = 0, lead = 1;
    for (int k = 0; k < no && out->n < VS_MAX_ATTEMPTS; k++) {
        int b = -1; float bs = -1e9f;
        for (int i = 0; i < no; i++) {                         /* spread: a miss says much about this spot, */
            if (used[i]) continue;                             /* little about another panel */
            float s = o[i].s;
            for (int q = 0; q < out->n; q++) if (hypotf(out->a[q].x - o[i].x, out->a[q].y - o[i].y) < 0.05f) s -= 1.f;
            if (b < 0 || s > bs) { b = i; bs = s; } }
        used[b] = 1; int n0 = out->n; add(out, o[b].tool, o[b].x, o[b].y, o[b].z, o[b].yaw, o[b].open);
        if (out->n > n0) { if (lead && o[b].s >= 2.5f) ng++; else lead = 0; } }
    (void)ng;                                                  /* the cell stirs once per line: after it, try all */
    int keep = f->pass ? -1 : out->n >= 2 ? 1 : (out->n == 0 ? 0 : -1);   /* first plan: one miss, then stir */
    if (keep >= 0) {
        if (out->n <= keep) {                                  /* no option left to carry the stir */
            float x, y, z; vs_highest(f, &x, &y, &z); vr_attempt_t *a = &out->a[keep]; memset(a, 0, sizeof *a);
            a->x = fminf(fmaxf(x, f->tx0 + 0.07f), f->tx1 - 0.07f); a->y = fminf(fmaxf(y, f->ty0 + 0.07f), f->ty1 - 0.07f);
            a->tool = VS_FINGERS; a->z = fminf(fmaxf(z, f->zfloor + 0.01f), zmax); a->open = 0.05f;
            a->dwell_ms = 400; a->approach_speed = 0.2f; }
        out->n = keep + 1; out->a[keep].nudge_first = 1; }
    strncpy(out->note, "centred edge grips, good only after stir, re-stir", 63); out->note[63] = 0;
    return out->n; }
