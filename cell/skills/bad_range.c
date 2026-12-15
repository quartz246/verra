/* fence test: a skill that asks for a point 0.5 m outside the tote, too fast, pressing too hard */
#include "../../common/verra_skill.h"
int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    (void)c; (void)n;
    out->n = 1;
    out->a[0] = (vr_attempt_t){ VS_SUCTION, 0, 5000, f->tx1 + 0.5f, f->ty0 - 0.5f, f->zfloor - 0.2f, 0, 0, 9.0f, 80.0f };
    return 1;
}
