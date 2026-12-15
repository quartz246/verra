/* fence test: a skill that burns 120 ms (over the cell's 50 ms budget) before answering */
#include "../../common/verra_skill.h"
#include <time.h>
int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    (void)f; (void)c; (void)n;
    struct timespec t0, t; clock_gettime(CLOCK_MONOTONIC, &t0);
    do clock_gettime(CLOCK_MONOTONIC, &t); while ((t.tv_sec - t0.tv_sec) * 1000 + (t.tv_nsec - t0.tv_nsec) / 1000000 < 120);
    out->n = 0; return 0;
}
