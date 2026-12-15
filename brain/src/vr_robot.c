/* SPDX-License-Identifier: MIT
 * vr_robot.c - one mobile robot = one process with its own 100 Hz loop.
 *
 * Every cycle (absolute-time clock_nanosleep, so the period never drifts):
 *   1. pose = where the current segment puts the robot at this instant
 *   2. MsgSend(status) to the brain, reply = the command (segment + action), bounded by a timeout
 *   3. a reply never blocks the loop: on timeout the robot keeps its current segment
 * Safety rules that live in the robot itself:
 *   - action STOPPED_PERSON / DOWN / WAITING hold the pose the brain sent (no motion)
 *   - command lease: no fresh reply for VR_LEASE_MS -> hold in place, report WAITING
 *   - no teleporting: at most one nominal period of motion per cycle, along the segment
 *   - brain gone for VR_ORPHAN_MS -> exit (the brain restarts us when it comes back)
 *
 * usage: vr_robot --id N [--x m --y m --h rad] [--prio P] [--name ipc-name] [--stats-every s]
 */
#define _GNU_SOURCE
#include "vr_ipc.h"
#include "vr_robot_core.h"
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define VR_ORPHAN_MS 5000
#define PERIOD_NS VR_ROBOT_PERIOD_NS

static volatile sig_atomic_t g_quit;
static void on_term(int s) { (void)s; g_quit = 1; }

int main(int argc, char **argv)
{
    int id = -1, prio = 0, stats_every = getenv("VR_ROBOT_STATS_S") ? atoi(getenv("VR_ROBOT_STATS_S")) : 0;   /* env: inherited from the brain */
    float turn_dps = 180.0f, accel = 1.5f, vmax = 1.5f;
    float x = 0, y = 0, h = 0;
    const char *name = vr_ipc_name();
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--id") && i + 1 < argc) id = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--x") && i + 1 < argc) x = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--y") && i + 1 < argc) y = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--h") && i + 1 < argc) h = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--prio") && i + 1 < argc) prio = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--name") && i + 1 < argc) name = argv[++i];
        else if (!strcmp(argv[i], "--stats-every") && i + 1 < argc) stats_every = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--turn-dps") && i + 1 < argc) turn_dps = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--accel") && i + 1 < argc) accel = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--vmax") && i + 1 < argc) vmax = (float)atof(argv[++i]);
    }
    if (id < 0 || id >= VR_MAX_ROBOTS) { fprintf(stderr, "vr_robot: --id 0..%d required\n", VR_MAX_ROBOTS - 1); return 2; }
    signal(SIGTERM, on_term);
    signal(SIGINT, on_term);

    if (prio > 0) {
        struct sched_param sp = { .sched_priority = prio };
        if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) != 0)
            fprintf(stderr, "vr_robot %d: SCHED_FIFO %d refused, default priority\n", id, prio);
    }

    vr_cli_t cli;
    vr_cli_open(&cli, name);              /* failure is fine: the call reconnects */

    vr_robot_sim_t R;
    vr_robot_cmd_t rep;
    vr_robot_core_init(&R, id, x, y, h, turn_dps, accel, vmax, vr_now_ns());

    /* stagger: each robot runs its cycle at its own phase within the period, so 60 robots do not all message the
     * brain in the same instant (a burst of 60 made the last ones miss their reply timeout) */
    uint64_t next = vr_now_ns() + PERIOD_NS + (uint64_t)((id * 37) % 100) * (PERIOD_NS / 100);
    uint64_t late_max = 0, late_sum = 0, cycles = 0, t_stats = vr_now_ns();
    uint64_t late_full = 0, lhist[201] = { 0 };   /* cycles a full period (or more) late; lateness histogram in 100 us bins, the last bin = 20 ms or more */

    while (!g_quit) {
        /*@region robot.loop_timing*/
        struct timespec ts = { (time_t)(next / 1000000000ull), (long)(next % 1000000000ull) };
        while (clock_nanosleep(CLOCK_MONOTONIC, VR_SLEEP_FLAGS, &ts, NULL) == EINTR && !g_quit) { }
        uint64_t now = vr_now_ns();
        uint64_t late = now > next ? now - next : 0;
        next += PERIOD_NS;
        if (now > next + 10 * PERIOD_NS) next = now + PERIOD_NS;   /* after a long stall, re-phase */
        cycles++; late_sum += late; if (late > late_max) late_max = late;
        if (late >= PERIOD_NS) late_full++;
        { uint64_t b = late / 100000ull; lhist[b > 200 ? 200 : b]++; }
        /*@end*/

        /* 1. move along the current command and fill the status (vr_robot_core.c: segment, lease, turn, drive) */
        vr_robot_core_step(&R, now, late);
        if (getenv("VR_ROBOT_DEBUG") && atoi(getenv("VR_ROBOT_DEBUG")) == id && cycles % 3 == 0)
            fprintf(stderr, "dbg t=%.3f act=%d pos=(%.3f,%.3f) vel=%.2f h=%.0f seg=(%.2f,%.2f)->(%.2f,%.2f) dur=%.0fms\n",
                    (now % 100000000000ull) / 1e9, R.cmd.action, R.st.x, R.st.y, R.vel, R.st.heading * 57.3,
                    R.cmd.fx, R.cmd.fy, R.cmd.tx, R.cmd.ty, R.cmd.seg_dur_ns / 1e6);

        /*@region robot.ipc*/
        /* 2. report, get the command: MsgSend(status) -> reply(cmd), bounded by a kernel timeout */
        int r = vr_cli_call(&cli, &R.st, sizeof R.st, &rep, sizeof rep, 8000);   /* < one period */
        if (r == 1 && rep.magic == VR_MAGIC_CMD) {
            if (rep.quit) break;
            vr_robot_core_reply(&R, &rep, vr_now_ns());
        } else if (vr_now_ns() - R.last_reply > VR_ORPHAN_MS * 1000000ull) {
            fprintf(stderr, "vr_robot %d: brain silent %d ms, exiting\n", id, VR_ORPHAN_MS);
            break;
        }
        /*@end*/

        if (stats_every > 0 && now - t_stats > (uint64_t)stats_every * 1000000000ull) {
            uint64_t acc = 0; int p99 = 0; for (int b = 0; b <= 200; b++) { acc += lhist[b]; if (acc * 100 >= cycles * 99) { p99 = b; break; } }
            fprintf(stderr, "vr_robot %d: cycles %llu late_full %llu late_full_pct %.3f late_p99_us %d late_mean_us %.1f late_max_us %.1f sends %llu timeouts %llu reconnects %llu lease_holds %llu refused %llu\n",
                    id, (unsigned long long)cycles, (unsigned long long)late_full, cycles ? 100.0 * late_full / cycles : 0.0, (p99 + 1) * 100,
                    cycles ? late_sum / 1000.0 / cycles : 0.0, late_max / 1000.0,
                    (unsigned long long)cli.sends, (unsigned long long)cli.timeouts, (unsigned long long)cli.reconnects, (unsigned long long)R.lease_holds, (unsigned long long)R.refused);
            t_stats = now;
        }
    }
    vr_cli_close(&cli);
    return 0;
}
