/* lean_panel - sheet panels (240x170x9 mm, 1 kg) standing leaned against the tote wall or each other.
 * The visible faces are steep (far over the cup's tilt limit) and the top edge is 9 mm wide, narrower than
 * the 36 mm cup: suction almost never seals. Fingers closing ACROSS the 9 mm top edge hold, if the jaw sits
 * near the middle of the edge (a 1 kg panel gripped near one end twists out).
 * Plan: built-in finger grasps, slid to the middle of their panel's top edge when both fingers still fit,
 * ranked by score, centring, free finger room; two tries, then nudge and re-plan on the new frame.
 */
#include "../common/verra_skill.h"
#include <math.h>
#include <string.h>

static int inside(const vr_frame_t *f, float x, float y, float z)
{
    return x > f->tx0 + 0.003f && x < f->tx1 - 0.003f && y > f->ty0 + 0.003f && y < f->ty1 - 0.003f &&
           z >= f->zfloor + 0.002f && z <= f->zfloor + 0.298f;
}

static int fits(const vr_frame_t *f, float x, float y, float z, float yaw, float open)
{
    float d = 0.5f * open + 0.5f * VS_F_T, ux = cosf(yaw) * d, uy = sinf(yaw) * d;
    return vs_finger_floor(f, x + ux, y + uy, yaw) <= z - 0.003f &&
           vs_finger_floor(f, x - ux, y - uy, yaw) <= z - 0.003f;
}

/* score one finger candidate; may move it to the middle of the panel edge (writes *a) */
static float plan_one(const vr_frame_t *f, const vr_cand_t *c, vr_attempt_t *a)
{
    memset(a, 0, sizeof *a);
    a->tool = VS_FINGERS; a->dwell_ms = 400; a->approach_speed = 0.3f;
    a->x = c->x; a->y = c->y; a->z = c->z; a->yaw = c->yaw;
    a->open = c->open > VS_F_MAXOPEN ? VS_F_MAXOPEN : c->open;
    float s = c->score + 1.f * (c->z - f->zfloor);
    if (!fits(f, a->x, a->y, a->z, a->yaw, a->open)) s -= 1.5f;
    float cx, cy;
    float wj = vs_width(f, c->x, c->y, c->yaw, 0.010f, &cx, &cy);    /* one 9 mm edge, not two panels */
    if (wj < 0.f || wj > a->open - 0.006f) s -= 0.6f;
    else if (wj > 0.030f) s -= 0.3f;
    float we = vs_width(f, c->x, c->y, c->yaw + 1.5707963f, 0.015f, &cx, &cy);   /* along the edge */
    if (we < 0.f) return s - 0.3f;
    float off = hypotf(cx - c->x, cy - c->y);
    if (we > 0.08f && we < 0.27f && off > 0.012f) {                 /* one panel's edge: centre on it */
        float nz = c->z + vs_z(f, cx, cy) - vs_z(f, c->x, c->y);
        if (inside(f, cx, cy, nz) && fits(f, cx, cy, nz, a->yaw, a->open)) {
            a->x = cx; a->y = cy; a->z = nz; off = 0.f;
        }
    }
    return s - (we < 0.27f ? 4.f : 1.f) * off;
}

static void set_note(vr_plan_t *out, const char *m)
{
    int i = 0;
    for (; m[i] && i < 63; i++) out->note[i] = m[i];
    out->note[i] = 0;
}

int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    float sc[VS_MAX_CANDS];
    vr_attempt_t at[VS_MAX_CANDS];
    int used[VS_MAX_CANDS];
    if (n > VS_MAX_CANDS) n = VS_MAX_CANDS;
    if (n < 0) n = 0;
    memset(used, 0, sizeof used);
    out->n = 0;
    for (int i = 0; i < n; i++) {
        sc[i] = -1e9f;
        if (c[i].tool != VS_FINGERS || c[i].open < 0.025f || !inside(f, c[i].x, c[i].y, c[i].z)) continue;
        sc[i] = plan_one(f, &c[i], &at[i]);
    }
    int nf = f->pass == 0 ? 2 : 4;                       /* first frame: two tries, then stir */
    for (int k = 0; k < nf; k++) {
        int best = -1; float bs = -1e8f;
        for (int i = 0; i < n; i++) {
            if (used[i] || sc[i] < -1e8f) continue;
            float s = sc[i];
            for (int q = 0; q < out->n; q++)            /* spread the tries */
                if (hypotf(out->a[q].x - at[i].x, out->a[q].y - at[i].y) < 0.03f) s -= 1.f;
            if (s > bs) { bs = s; best = i; }
        }
        if (best < 0) break;
        used[best] = 1;
        out->a[out->n++] = at[best];
    }
    if (f->pass == 0) {                                  /* then stir and re-plan on the new frame */
        float x, y, z; vs_highest(f, &x, &y, &z);
        float m = 0.03f;
        x = fminf(fmaxf(x, f->tx0 + m), f->tx1 - m);
        y = fminf(fmaxf(y, f->ty0 + m), f->ty1 - m);
        z = fminf(fmaxf(vs_z(f, x, y), f->zfloor + 0.01f), f->zfloor + 0.29f);
        vr_attempt_t *a = &out->a[out->n++];
        memset(a, 0, sizeof *a);
        a->tool = VS_FINGERS; a->nudge_first = 1; a->dwell_ms = 400;
        a->x = x; a->y = y; a->z = z; a->yaw = 0; a->open = 0.06f; a->approach_speed = 0.3f;
        set_note(out, "fingers on panel edge middle, then nudge");
        return out->n;
    }
    /* after the nudge: remaining slots get the flattest suction spots (rarely holds) */
    while (out->n < VS_MAX_ATTEMPTS) {
        int best = -1; float bs = -1e8f;
        for (int i = 0; i < n; i++) {
            if (used[i] || c[i].tool != VS_SUCTION || !inside(f, c[i].x, c[i].y, c[i].z)) continue;
            float s = c[i].score - 0.05f * vs_slope_deg(f, c[i].x, c[i].y) - 0.2f * vs_rough_mm(f, c[i].x, c[i].y);
            if (s > bs) { bs = s; best = i; }
        }
        if (best < 0) break;
        used[best] = 1;
        vr_attempt_t *a = &out->a[out->n++];
        memset(a, 0, sizeof *a);
        a->tool = VS_SUCTION; a->dwell_ms = 300;
        a->x = c[best].x; a->y = c[best].y; a->z = c[best].z;
        a->approach_speed = 0.2f; a->press_mm = 5.f;
    }
    set_note(out, "fingers on panel edge middle (after nudge)");
    return out->n;
}
