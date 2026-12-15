/* tool3_demo (qnx3, Dec 14) - test of the v1.1 own-tool path, NOT an agent program: the built-in net's top suction
 * spots, tried with this program's own tool (tool3_demo.tool.json beside this file) instead of the 18 mm cup. */
#include "verra_skill.h"
int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    out->n = 0;
    if (!f->tool3) return 0;                                     /* no tool of our own: let the built-in chooser work */
    for (int i = 0; i < n && out->n < 3; i++) {
        if (c[i].tool != VS_SUCTION) continue;
        vr_attempt_t *a = &out->a[out->n++];
        a->tool = VS_TOOL3; a->x = c[i].x; a->y = c[i].y; a->z = vs_cup_z(f, c[i].x, c[i].y);
        a->yaw = 0; a->open = 0; a->approach_speed = 0.3f; a->press_mm = 5; a->dwell_ms = 200;
    }
    out->note[0] = 'o'; out->note[1] = 'w'; out->note[2] = 'n'; out->note[3] = 0;
    return out->n;
}
