/* fence test: a skill that crashes (null pointer write) on every call */
#include "../../common/verra_skill.h"
int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    (void)f; (void)c; (void)n; (void)out;
    volatile int *p = 0; *p = 1;
    return 0;
}
