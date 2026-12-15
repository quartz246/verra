/* box_lean - closed carton 160x100x120 mm, 0.60 kg, often leaning in the tote.
 * Field: the cup held on level faces (cartons lying flat), missed on the tilted top of leaning cartons
 * (centre of mass far off the cup); built-in fingers never held (110 mm jaw, closed at arbitrary angles).
 * A carton tipped over an edge keeps two side faces VERTICAL: those run along the downhill direction of its
 * tilted top. Plan: cup at the centre of level faces; for leaning cartons, the wide jaw (slot 3) closing
 * across those vertical sides, perpendicular to the slope, shifted uphill toward the centre of mass. */
#include "../common/verra_skill.h"
#include <math.h>

#define NSEED 16
#define NPICK 6

typedef struct { float x, y, s; } seed_t;
typedef struct { int tool; float x, y, z, yaw, open, s; } pick_t;

static void put(vr_plan_t *out, const vr_frame_t *f, const pick_t *p, int nudge)
{
    vr_attempt_t *a = &out->a[out->n++];
    float x = p->x, y = p->y, z = p->z, m = 0.01f;
    if (x < f->tx0 + m) x = f->tx0 + m;
    if (x > f->tx1 - m) x = f->tx1 - m;
    if (y < f->ty0 + m) y = f->ty0 + m;
    if (y > f->ty1 - m) y = f->ty1 - m;
    if (z < f->zfloor + 0.005f) z = f->zfloor + 0.005f;
    if (z > f->zfloor + 0.295f) z = f->zfloor + 0.295f;
    a->tool = (uint8_t)p->tool; a->nudge_first = (uint8_t)nudge; a->dwell_ms = 400;
    a->x = x; a->y = y; a->z = z; a->yaw = p->yaw; a->open = p->open;
    a->approach_speed = 0.15f; a->press_mm = p->tool == VS_SUCTION ? 6.0f : 0.0f;
}

static void add_seed(seed_t *sd, int *ns, float x, float y, float s)
{
    for (int q = 0; q < *ns; q++)                          /* one seed per 40 mm: keep the better */
        if (fabsf(sd[q].x - x) < 0.04f && fabsf(sd[q].y - y) < 0.04f) {
            if (s > sd[q].s) { sd[q].x = x; sd[q].y = y; sd[q].s = s; }
            return;
        }
    int k = *ns < NSEED ? (*ns)++ : -1;
    if (k < 0) {
        k = 0;
        for (int q = 1; q < NSEED; q++) if (sd[q].s < sd[k].s) k = q;
        if (sd[k].s >= s) return;
    }
    sd[k].x = x; sd[k].y = y; sd[k].s = s;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    seed_t sd[NSEED]; int ns = 0;
    pick_t pk[NPICK]; int np = 0;
    const vs_tool3_t *t3 = f->tool3;
    int jaw = t3 && t3->family == VS_FAM_FINGERS;
    float maxopen = jaw ? t3->max_open : VS_F_MAXOPEN;
    const float tlevel = 12.f, edge = VS_CUP_R + 0.004f;
    out->n = 0;
    for (int j = 3; j < f->h - 3; j += 5)                  /* seeds: tops of items on a 15 mm grid */
        for (int i = 3; i < f->w - 3; i += 5) {
            float zz = f->z[j * f->w + i];
            if (!(zz > f->zfloor + 0.03f)) continue;
            add_seed(sd, &ns, f->x0 + (i + 0.5f) * f->res, f->y0 + (j + 0.5f) * f->res, zz);
        }
    for (int k = 0; k < ns; k++) {                         /* one pick per face */
        vs_patch_t p; pick_t P;
        if (!vs_patch(f, sd[k].x, sd[k].y, &p) || p.area_m2 < 0.004f || p.tilt_deg > 50.f) continue;
        int dup = 0;
        for (int q = 0; q < np; q++)
            if (hypotf(pk[q].x - p.cx, pk[q].y - p.cy) < 0.05f) dup = 1;
        if (dup) continue;
        if (p.tilt_deg <= tlevel) {                        /* level face: cup at its centre */
            int ok = 0;
            for (int st = 0; st <= 4 && !ok; st++) {
                float u = st / 4.0f, x = p.cx + u * (sd[k].x - p.cx), y = p.cy + u * (sd[k].y - p.cy);
                if (fabsf(vs_z(f, x, y) - p.zmean) > 0.015f) continue;
                if (vs_slope_deg(f, x, y) > 15.f || vs_rough_mm(f, x, y) > 3.0f) continue;
                if (vs_edge_dist(f, x, y) < edge) continue;
                P.x = x; P.y = y; ok = 1;
            }
            if (!ok) continue;
            P.tool = VS_SUCTION; P.z = vs_cup_z(f, P.x, P.y); P.yaw = 0; P.open = 0;
            P.s = 1.f + 2.f * (p.zmean - f->zfloor) - 15.f * hypotf(P.x - p.cx, P.y - p.cy)
                - (p.area_m2 > 0.024f ? 0.6f : 0.f) - (p.area_m2 < 0.008f ? 0.4f : 0.f);
        } else {                                           /* leaning: jaw across the vertical sides */
            float d = 0.012f;
            float gx = vs_z(f, p.cx + d, p.cy) - vs_z(f, p.cx - d, p.cy);
            float gy = vs_z(f, p.cx, p.cy + d) - vs_z(f, p.cx, p.cy - d);
            float gl = hypotf(gx, gy);
            if (gl < 1e-5f) continue;
            gx /= gl; gy /= gl;                            /* uphill unit vector */
            float sh = 0.05f * sinf(p.tilt_deg * 0.01745f);  /* centre of mass lies uphill of the top centre */
            float x = p.cx + sh * gx, y = p.cy + sh * gy, cx, cy;
            float yaw = atan2f(gy, gx) + 1.5708f;
            float w = vs_width(f, x, y, yaw, 0.03f, &cx, &cy);
            if (w < 0.08f || w + 0.02f > maxopen) continue;
            float open = fminf(w + 0.035f, maxopen), zc = vs_z(f, cx, cy);
            float z = fmaxf(zc - 0.045f, f->zfloor + 0.01f), r = 0.5f * open + 0.5f * VS_F_T;
            float c0 = cosf(yaw), s0 = sinf(yaw);
            if (vs_finger_floor(f, cx + r * c0, cy + r * s0, yaw) > z - 0.003f) continue;
            if (vs_finger_floor(f, cx - r * c0, cy - r * s0, yaw) > z - 0.003f) continue;
            P.tool = jaw ? VS_TOOL3 : VS_FINGERS; P.x = cx; P.y = cy; P.z = z; P.yaw = yaw; P.open = open;
            P.s = 2.f * (zc - f->zfloor) - 0.01f * p.tilt_deg;
        }
        if (np == NPICK && pk[NPICK - 1].s >= P.s) continue;
        int q = np < NPICK ? np++ : NPICK - 1;
        pk[q] = P;
        for (; q > 0 && pk[q].s > pk[q - 1].s; q--) { pick_t t = pk[q]; pk[q] = pk[q - 1]; pk[q - 1] = t; }
    }
    /* plan: best picks (level cups first), at most 3; on the first look, then stir and look again */
    for (int q = 0; q < np && out->n < 3; q++) put(out, f, &pk[q], 0);
    pick_t H = {VS_SUCTION, 0, 0, 0, 0, 0, 0};
    float hz; vs_highest(f, &H.x, &H.y, &hz); H.z = vs_cup_z(f, H.x, H.y);
    if (f->pass == 0) put(out, f, &H, 1);
    for (int i = 0; i < n && out->n == 0; i++)             /* after a stir, nothing seen: built-in cup point */
        if (c[i].tool == VS_SUCTION) { H.x = c[i].x; H.y = c[i].y; H.z = c[i].z; put(out, f, &H, 0); }
    if (out->n == 0) put(out, f, &H, 0);
    const char *m = "cup on level faces, wide jaw on leaning";
    for (int i = 0; m[i] && i < 63; i++) { out->note[i] = m[i]; out->note[i + 1] = 0; }
    return out->n;
}
