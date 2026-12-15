/* SPDX-License-Identifier: MIT
 * vr_skill - runs ONE skill (a pick program for one kind, common/verra_skill.h) as its own process and serves plan
 * requests from vr_cell. Built per skill:  make skill SKILL=skills/hose_coil_v1.c  ->  build/<target>/skills/hose_coil_v1
 *
 *   vr_skill --name hose_coil_v1
 *
 * The skill function runs here, never inside vr_cell. A skill that takes longer than 200 ms ends this process
 * (SIGALRM): the cell has long since used its built-in chooser, counts a strike, and the supervisor restarts us.
 * State: VS_STATE_BYTES per SKU, kept here between calls.
 */
#include "../../common/verra_skill.h"
#include "skill_ipc.h"
#include "ipc.h"
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <unistd.h>

static void on_alarm(int sig) { (void)sig; static const char m[] = "vr_skill: skill ran over 200 ms, exiting\n"; ssize_t r = write(2, m, sizeof m - 1); (void)r; _exit(3); }

static unsigned char rxbuf[sizeof(vsk_req_t) + sizeof(float) * VSK_MAX_PX + 4 + sizeof(vs_tool3_t)];
static uint8_t state[64][VS_STATE_BYTES];

int main(int argc, char **argv)
{
    const char *name = NULL;
    for (int i = 1; i < argc; i++) if (!strcmp(argv[i], "--name") && i + 1 < argc) name = argv[++i];
    if (!name) { fprintf(stderr, "usage: vr_skill --name NAME\n"); return 2; }
    vsk_srv_t s; if (vsk_srv_open(&s, name) < 0) { perror("vr_skill: open"); return 1; }
    signal(SIGALRM, on_alarm);
    printf("vr_skill %s up (skill API v%d)\n", name, VS_VERSION); fflush(stdout);
    for (;;) {
        int n = vsk_srv_recv(&s, rxbuf, sizeof rxbuf);
        if (n < (int)sizeof(vsk_req_t)) continue;
        vsk_req_t *rq = (vsk_req_t *)rxbuf;
        vsk_rep_t rp; memset(&rp, 0, sizeof rp); rp.magic = VSK_MAGIC;
        if (rq->magic != VSK_MAGIC || rq->w <= 0 || rq->h <= 0 || (long)rq->w * rq->h > VSK_MAX_PX ||
            n < (int)(sizeof *rq + sizeof(float) * (size_t)rq->w * rq->h) || rq->ncand < 0 || rq->ncand > VS_MAX_CANDS ||
            rq->nlog < 0 || rq->nlog > VS_LOG_N) { rp.status = -100; vsk_srv_reply(&s, &rp); continue; }
        vr_frame_t f = { rq->w, rq->h, rq->x0, rq->y0, rq->res, rq->zfloor, rq->zwall, rq->tx0, rq->ty0, rq->tx1, rq->ty1,
                         (const float *)(rxbuf + sizeof *rq), rq->sku, rq->pass, rq->log, rq->nlog,
                         state[(unsigned)rq->sku % 64], NULL };
        {   /* v1.1: the program's own tool, sent after the frame as magic + vs_tool3_t */
            size_t off = sizeof *rq + sizeof(float) * (size_t)rq->w * rq->h; uint32_t mg;
            if ((size_t)n >= off + 4 + sizeof(vs_tool3_t)) { memcpy(&mg, rxbuf + off, 4); if (mg == VSK_TOOL3_MAGIC) f.tool3 = (const vs_tool3_t *)(rxbuf + off + 4); }
        }
        struct itimerval it = { {0, 0}, {0, 200000} }; setitimer(ITIMER_REAL, &it, NULL);
        uint64_t t0 = vr_now_ns();
        rp.status = skill_plan(&f, rq->cand, rq->ncand, &rp.plan);
        rp.ms = (float)((vr_now_ns() - t0) / 1e6);
        struct itimerval off = { {0, 0}, {0, 0} }; setitimer(ITIMER_REAL, &off, NULL);
        rp.plan.note[sizeof rp.plan.note - 1] = 0;
        vsk_srv_reply(&s, &rp);
    }
}
