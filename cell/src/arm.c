/* SPDX-License-Identifier: MIT
 * arm.c - see arm.h. Kinematics and motion law from cell.c; geometry from verra.h (VR_ARM_*).
 */
#include "arm.h"
#include "ipc.h"
#include "../../common/verra.h"
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <semaphore.h>
#include <string.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>

static long TICK_NS = 1000000L;      /* loop period; 1 kHz by default (arm_set_hz) */
void arm_set_hz(int hz) { if (hz >= 100 && hz <= 2000) TICK_NS = 1000000000L / hz; }
/* QNX: ask for precise timer expiry (TIMER_PRECISE) so our 1 kHz loop wakes on its tick. */
#ifdef TIMER_PRECISE
#define ARM_TIMER_PRECISE TIMER_PRECISE
#else
#define ARM_TIMER_PRECISE 0
#endif
#define ARM_TICK_LEAD_NS 100000L       /* deadlines 100 us before the OS tick the first wake-up landed on (see loop()) */
#define HFINE 10000                      /* lateness histogram: 1 us bins up to 10 ms ... */
#define HBINS (HFINE + 1000)             /* ... then 1 ms bins up to 1 s (the old single overflow bin capped p99 at 10 ms) */

static int mode; static double speed = 1;
static int rt_ok;

/* handoff worker -> loop */
static const seg_t *volatile req_segs; static volatile int req_n;
static atomic_int req_flag, moving;
static atomic_uint done_seq;
static sem_t done_sem;      /* the loop posts it when a path ends: no polling timer beside the loop (our earlier
                              * 2 ms poller made our own loop wake later) */

/* the loop's own state */
static v3 cur_pos, from;
static int grip;

/* snapshot for telemetry (seqlock) */
static atomic_uint snap_seq;
static double snap_q[4]; static v3 snap_tool; static int snap_grip;

/* lateness: the loop fills hist; the reader asks for a swap */
static uint32_t hist[HBINS + 1], hcopy[HBINS + 1];
static uint64_t h_ticks, h_missed, c_ticks, c_missed; static double h_max, c_max;
static atomic_int swap_req;
static atomic_uint win_max_us, win_ticks;
/* raw per-tick lateness for timing tests (arm_record): memory stores only inside the loop, written out later */
static float *rec_buf; static long rec_cap; static atomic_long rec_n;   /* live window for `cell watch`: worst lateness and ticks since the last read */

/* ---- the arm: the QNX "Baby Robot Arm" joint chain (github.com/qnx/Baby-Robot-Arm-with-Gamepad-Control, Apache-2.0),
 * scaled up (cell/BABY_ARM.md). Joints: base yaw, shoulder pitch, elbow pitch, wrist pitch, wrist roll, gripper.
 * Link lengths from its src/ik_solver/config/arm5dof.urdf (desktop metres) x ARM_SCALE; joint limits from the same URDF.
 * Ours, adapted to picking: the 90-degree quick-change tool flange (tool straight down at wrist pitch 0 relative to a
 * horizontal forearm), the suction cup as a second tool, the 1 kHz loop. q[0..3] = yaw, shoulder, elbow, wrist pitch
 * (rad, our convention: shoulder = lean from vertical toward the target, elbow = fold, pitch keeps the tool vertical);
 * wrist roll and gripper are set from the tool yaw / opening (arm_set_tool). */
#define ARM_SCALE 6.25
#define VR_DOCK_Y_V22 (-0.70)                   /* contract v2.2 dock line */
#define BA_H   (0.0963 * ARM_SCALE)            /* shoulder axis above the base plate (URDF: 0.056 + 0.0403) */
#define BA_OFF (0.0139 * ARM_SCALE)            /* shoulder axis behind the base yaw axis */
#define BA_L1  (0.1200 * ARM_SCALE)            /* shoulder -> elbow */
#define BA_L2  (0.09011 * ARM_SCALE)           /* elbow -> wrist pitch (0.0898 with the 0.0075 offset) */
#define BA_L3  0.25                            /* ours: wrist pitch axis -> tool tip, through the 90-degree flange */
#define BA_MOUNT (-M_PI / 2)                   /* the base faces -y (between the docks); yaw window +-135 deg around it */
#define LIM_YAW 2.356
#define LIM_SH  2.356
#define LIM_EL  2.356
#define LIM_WR  1.5708
#define MARGIN  0.035                          /* 2 deg kept clear of every limit */
static int use_v1;                             /* VERRA_ARM=v1: the previous generic arm (for comparisons only) */
static long reach_calls, reach_lost, run_fail;   /* run_fail: planned paths refused for an unreachable point */           /* targets the previous arm reached that this one cannot */

static int ik_v1(v3 t, double q[4])
{
    double yaw = atan2(t.y, t.x), r = hypot(t.x, t.y);
    double dx = r, dz = t.z + VR_ARM_L3 - VR_ARM_H0;
    double L1 = VR_ARM_L1, L2 = VR_ARM_L2;
    double c2 = (dx*dx + dz*dz - L1*L1 - L2*L2) / (2*L1*L2);
    if (c2 > 1 || c2 < -1) return -1;
    double q2 = -acos(c2), q1 = atan2(dz, dx) - atan2(L2*sin(q2), L1 + L2*cos(q2));
    q[0] = yaw; q[1] = q1; q[2] = q2; q[3] = -M_PI/2 - q1 - q2;
    return 0;
}
static int ik_baby(v3 t, double q[4])
{
    double yaw = atan2(t.y, t.x), rel = yaw - BA_MOUNT;
    while (rel > M_PI) rel -= 2 * M_PI;
    while (rel < -M_PI) rel += 2 * M_PI;
    if (fabs(rel) > LIM_YAW - MARGIN) return -1;
    double dr = hypot(t.x, t.y) + BA_OFF, dz = t.z + BA_L3 - BA_H, d2 = dr*dr + dz*dz;
    double c = (d2 - BA_L1*BA_L1 - BA_L2*BA_L2) / (2 * BA_L1 * BA_L2);
    if (c > 1 || c < -1) return -1;
    double b = acos(c);                                         /* fold, 0..pi */
    double a = atan2(dr, dz) - atan2(BA_L2 * sin(b), BA_L1 + BA_L2 * cos(b));
    double p = M_PI / 2 - (a + b);
    if (fabs(a) > LIM_SH - MARGIN || b < MARGIN || b > LIM_EL - MARGIN || fabs(p) > LIM_WR - MARGIN) return -1;
    q[0] = BA_MOUNT + rel; q[1] = a; q[2] = b; q[3] = p;
    return 0;
}
int arm_ik(v3 t, double q[4])
{
    if (use_v1) return ik_v1(t, q);
    int r = ik_baby(t, q);
    double q1[4]; reach_calls++; if (r && ik_v1(t, q1) == 0) reach_lost++;
    return r;
}
void arm_reach_stats(long *calls, long *lost) { *calls = reach_calls; *lost = reach_lost; }
long arm_run_fails(void) { return run_fail; }

/* IK with the yaw unwrapped to the solution nearest yaw_ref: joints never jump 2*pi at the atan2 seam */
static int ik_near(v3 t, double q[4], double yaw_ref)
{
    if (arm_ik(t, q)) return -1;
    if (!use_v1) return 0;                     /* the baby arm's yaw stays inside its +-135 deg window: no unwrap */
    while (q[0] - yaw_ref > M_PI) q[0] -= 2 * M_PI;
    while (q[0] - yaw_ref < -M_PI) q[0] += 2 * M_PI;
    return 0;
}

static v3 fk(const double q[4])
{
    if (use_v1) {
        double r = VR_ARM_L1 * cos(q[1]) + VR_ARM_L2 * cos(q[1] + q[2]);
        return (v3){ r * cos(q[0]), r * sin(q[0]), VR_ARM_H0 + VR_ARM_L1 * sin(q[1]) + VR_ARM_L2 * sin(q[1] + q[2]) - VR_ARM_L3 };
    }
    double r = -BA_OFF + BA_L1 * sin(q[1]) + BA_L2 * sin(q[1] + q[2]);
    return (v3){ r * cos(q[0]), r * sin(q[0]), BA_H + BA_L1 * cos(q[1]) + BA_L2 * cos(q[1] + q[2]) - BA_L3 };
}

/* wrist roll and gripper: the fingers' yaw about the vertical tool and their opening */
static double tool_yaw, tool_open = 0.06;
void arm_set_tool(double yaw, double open) { tool_yaw = yaw; if (open > 0) tool_open = open; }
static double roll_for(double base_yaw)
{
    double r = tool_yaw - base_yaw;               /* fingers are symmetric: any yaw is reachable within +-90 deg */
    while (r > M_PI / 2) r -= M_PI;
    while (r < -M_PI / 2) r += M_PI;
    return r;
}
int arm_is_baby(void) { return !use_v1; }

/* Floor safety (v2.2, qnx2's check): robots pass under the outer part of the 1.3 m swing. Rule: any point of the arm
 * (elbow, wrist, tool tip) more than 1.0 m from the base axis must be over the arm's own dock zones (the two tote
 * footprints + 25 mm) or higher than 0.75 m (a carried tote's top 0.52 m + margin). Every planned path is sampled
 * (20 points per segment) and violations counted; arm_run refuses a path that would break the rule. */
#define SWING_R 1.0
#define SWING_Z 0.75
static long swing_viol;
static int in_dock_zone(double x, double y)
{
    double dy = VR_DOCK_Y_V22;
    return (x > -0.700 && x < -0.050 && y > dy - 0.226 && y < dy + 0.226) ||
           (x >  0.150 && x <  0.600 && y > dy - 0.175 && y < dy + 0.175);
}
static int pose_violates(const double q[4])
{
    if (use_v1) return 0;
    double re = -BA_OFF + BA_L1 * sin(q[1]), ze = BA_H + BA_L1 * cos(q[1]);
    double rw = re + BA_L2 * sin(q[1] + q[2]), zw = ze + BA_L2 * cos(q[1] + q[2]);
    double pr[3] = { re, rw, rw }, pz[3] = { ze, zw, zw - BA_L3 };
    for (int k = 0; k < 3; k++) {
        if (fabs(pr[k]) <= SWING_R || pz[k] >= SWING_Z) continue;
        if (in_dock_zone(pr[k] * cos(q[0]), pr[k] * sin(q[0]))) continue;
        return 1;
    }
    return 0;
}
long arm_swing_violations(void) { return swing_viol; }


#define QDOT_PLAN 2.5      /* rad/s: the planner times joint moves so no joint exceeds this (limit stated: 3 rad/s) */
#define JS_MIN_XY 0.05     /* moves with more horizontal travel than this run in joint space */

double arm_movetime(v3 a, v3 b, double vmax)
{
    double d = sqrt((a.x-b.x)*(a.x-b.x)+(a.y-b.y)*(a.y-b.y)+(a.z-b.z)*(a.z-b.z));
    double t = 1.875*d/vmax; return t < 0.35 ? 0.35 : t;
}

static double last_q[4];
static void publish_q(v3 p, const double q[4], int g)
{
    atomic_fetch_add_explicit(&snap_seq, 1, memory_order_acq_rel);
    memcpy(snap_q, q, sizeof snap_q); snap_tool = p; snap_grip = g;
    atomic_fetch_add_explicit(&snap_seq, 1, memory_order_acq_rel);
}
static void publish(v3 p, int g) { double q[4]; if (ik_near(p, q, last_q[0]) == 0) memcpy(last_q, q, sizeof q); publish_q(p, last_q, g); }

/* worst joint rates since the last read (rad/s), for `cell loop` */
static double qd_max[3], qd_copy[3];
/* per-tick compute time (wake -> end of the tick's work), to tell work from wake-up delay */
static double work_max, work_sum, work_max_c, work_mean_c; static long work_n;

/*@region arm_loop*/
static void *loop(void *arg)
{
    (void)arg;
    /* Phase the schedule to the OS timer: on a target whose timers fire on a clock tick, a wake-up comes at the first tick
     * at or after the deadline, so a deadline placed exactly on a tick can slip to the next one. So: sleep once (that wake-up
     * is on a tick), then put every deadline ARM_TICK_LEAD before a tick. Where timers are not tick-bound this only shifts
     * the start by a fraction of a period. */
    struct timespec next; clock_gettime(CLOCK_MONOTONIC, &next);
    { struct timespec one = { 0, TICK_NS }; clock_nanosleep(CLOCK_MONOTONIC, 0, &one, NULL); clock_gettime(CLOCK_MONOTONIC, &next);
      long lead = ARM_TICK_LEAD_NS; next.tv_nsec -= lead; if (next.tv_nsec < 0) { next.tv_nsec += 1000000000L; next.tv_sec--; } }
    const seg_t *segs = NULL; int nseg = 0, s = 0, js = 0; double tseg = 0, qa[4] = {0}, qb[4] = {0};
    for (;;) {
        next.tv_nsec += TICK_NS; if (next.tv_nsec >= 1000000000L) { next.tv_nsec -= 1000000000L; next.tv_sec++; }
        while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME | ARM_TIMER_PRECISE, &next, NULL) == EINTR) ;
        struct timespec now; clock_gettime(CLOCK_MONOTONIC, &now);
        double late = (now.tv_sec - next.tv_sec) * 1e6 + (now.tv_nsec - next.tv_nsec) / 1e3;
        int b = late < 0 ? 0 : late < HFINE ? (int)late : HFINE + (int)((late - HFINE) / 1000.0);
        if (b > HBINS) b = HBINS;
        if (rec_buf) { long i = atomic_fetch_add_explicit(&rec_n, 1, memory_order_relaxed); if (i < rec_cap) rec_buf[i] = (float)late; }
        hist[b]++; h_ticks++; if (late > TICK_NS / 1000.0) h_missed++; if (late > h_max) h_max = late;
        { unsigned lu = (unsigned)(late < 0 ? 0 : late); if (lu > atomic_load_explicit(&win_max_us, memory_order_relaxed)) atomic_store_explicit(&win_max_us, lu, memory_order_relaxed);
          atomic_fetch_add_explicit(&win_ticks, 1, memory_order_relaxed); }
        if (atomic_load_explicit(&swap_req, memory_order_acquire)) {
            memcpy(hcopy, hist, sizeof hist); memset(hist, 0, sizeof hist);
            c_ticks = h_ticks; c_missed = h_missed; c_max = h_max; h_ticks = h_missed = 0; h_max = 0;
            memcpy(qd_copy, qd_max, sizeof qd_max); memset(qd_max, 0, sizeof qd_max);
            work_max_c = work_max; work_mean_c = work_n ? work_sum / work_n : 0; work_max = work_sum = 0; work_n = 0;
            atomic_store_explicit(&swap_req, 0, memory_order_release);
        }
        if (!segs && atomic_load_explicit(&req_flag, memory_order_acquire)) {
            segs = req_segs; nseg = req_n; s = 0; tseg = 0; from = cur_pos;
            atomic_store_explicit(&req_flag, 0, memory_order_release);
            atomic_store(&moving, 1);
        }
        v3 p = cur_pos; double q[4]; memcpy(q, last_q, sizeof q);
        if (segs) {
            const seg_t *g = &segs[s];
            double dur = g->dur / speed, dwell = g->dwell / speed;
            double u = tseg / dur; if (u > 1) u = 1;
            double m = u*u*u*(10 - 15*u + 6*u*u);          /* minimum jerk */
            if (tseg == 0) {                                /* segment start: joint space for travel, Cartesian for short/vertical */
                js = hypot(g->p.x - from.x, g->p.y - from.y) > JS_MIN_XY;
                if (js) { memcpy(qa, last_q, sizeof qa); if (ik_near(g->p, qb, qa[0])) js = 0; }
            }
            if (js) {                                       /* swings around the base, never across it */
                for (int k = 0; k < 4; k++) q[k] = qa[k] + (qb[k] - qa[k]) * m;
                p = fk(q);
            } else {
                p.x = from.x + (g->p.x - from.x)*m; p.y = from.y + (g->p.y - from.y)*m; p.z = from.z + (g->p.z - from.z)*m;
                if (ik_near(p, q, last_q[0])) memcpy(q, last_q, sizeof q);
            }
            if (u >= 1) grip = g->grip;
            tseg += TICK_NS / 1e9;
            if (tseg >= dur + dwell) {
                from = g->p; s++; tseg = 0;
                if (s >= nseg) { segs = NULL; atomic_store(&moving, 0); atomic_fetch_add(&done_seq, 1); sem_post(&done_sem); }
            }
        }
        for (int k = 0; k < 3; k++) { double r = fabs(q[k] - last_q[k]) * (1e9 / TICK_NS); if (r > qd_max[k]) qd_max[k] = r; }
        memcpy(last_q, q, sizeof q);
        cur_pos = p;
        publish_q(p, q, grip);  /* joint commands would go to the drives here */
        { struct timespec e; clock_gettime(CLOCK_MONOTONIC, &e);
          double wk = (e.tv_sec - now.tv_sec) * 1e6 + (e.tv_nsec - now.tv_nsec) / 1e3;
          if (wk > work_max) work_max = wk;
          work_sum += wk; work_n++; }
    }
    return NULL;
}

/*@end*/

void arm_record(long n) { rec_buf = calloc((size_t)n, sizeof(float)); rec_cap = rec_buf ? n : 0; }
long arm_record_dump(const char *path, double hz)
{
    FILE *f = fopen(path, "w"); if (!f) return -1;
    long n = atomic_load(&rec_n); if (n > rec_cap) n = rec_cap;
    fprintf(f, "tick,t_s,late_us\n");
    for (long i = 0; i < n; i++) fprintf(f, "%ld,%.6f,%.1f\n", i, i / hz, rec_buf[i]);
    fclose(f); return n;
}

void arm_work_us(double *mean, double *max) { *mean = work_mean_c; *max = work_max_c; }

void arm_joint_rates(double qd[3]) { memcpy(qd, qd_copy, sizeof qd_copy); }

void arm_window(unsigned *max_us, unsigned *ticks)
{ *max_us = atomic_exchange(&win_max_us, 0); *ticks = atomic_exchange(&win_ticks, 0); }

int arm_start(int m, double sp, int prio, v3 home)
{
    { const char *e = getenv("VERRA_ARM"); use_v1 = e && !strcmp(e, "v1"); }
    mode = m; speed = sp > 0 ? sp : 1; cur_pos = from = home;
    sem_init(&done_sem, 0, 0);
    arm_ik(home, last_q);
    publish(home, 0);
    if (mode == ARM_NONE) return 0;
    pthread_attr_t at; pthread_attr_init(&at);
    struct sched_param p = { .sched_priority = prio };
    pthread_attr_setinheritsched(&at, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&at, SCHED_FIFO);
    pthread_attr_setschedparam(&at, &p);
    pthread_t th;
    if (pthread_create(&th, &at, loop, NULL) == 0) { rt_ok = 1; return 0; }
    /* no permission for SCHED_FIFO (Linux without rtprio): run as a normal thread and say so */
    rt_ok = 0;
    return pthread_create(&th, NULL, loop, NULL) == 0 ? 0 : -1;
}

int arm_rt_ok(void) { return rt_ok; }

static double model_s;   /* --motion none: summed planned durations + dwells, i.e. what the moves would take at speed 1 */
double arm_model_s(void) { return model_s; }
void arm_model_reset(void) { model_s = 0; }
/* check one segment from (prev, qp): 0 ok (q filled, *seg re-timed), 1 unreachable, 2 breaks the swing rule */
static int check_seg(v3 prev, const double qp[4], seg_t *g, double q[4])
{
    if (ik_near(g->p, q, qp[0])) return 1;
    int js = hypot(g->p.x - prev.x, g->p.y - prev.y) > JS_MIN_XY;
    if (js) {   /* joint-space moves re-timed so no joint exceeds QDOT_PLAN (minimum jerk peaks at 1.875 x the mean rate) */
        double dq = 0; for (int k = 0; k < 3; k++) if (fabs(q[k] - qp[k]) > dq) dq = fabs(q[k] - qp[k]);
        double t = 1.875 * dq / QDOT_PLAN; if (t > g->dur) g->dur = t;
    }
    for (int k = 1; k <= 20; k++) {                    /* the path the loop will follow: joint or Cartesian */
        double u = k / 20.0, qs[4];
        if (js) { for (int j = 0; j < 4; j++) qs[j] = qp[j] + (q[j] - qp[j]) * u; }
        else { v3 m = { prev.x + (g->p.x - prev.x) * u, prev.y + (g->p.y - prev.y) * u, prev.z + (g->p.z - prev.z) * u };
               if (ik_near(m, qs, qp[0])) return 1; }
        if (pose_violates(qs)) return 2;
    }
    return 0;
}

/* plan check only (nothing moves, nothing counted): 0 if arm_run would accept the path as given or rerouted */
int arm_check(const seg_t *s, int n)
{
    double qp[4]; v3 prev = cur_pos; arm_ik(prev, qp); qp[0] = last_q[0];
    for (int i = 0; i < n; i++) {
        double q[4]; seg_t g = s[i];
        int r = check_seg(prev, qp, &g, q);
        if (r == 2 && !use_v1) {
            double zt = SWING_Z + 0.05, qa[4], qb[4], qc[4];
            seg_t a = { { prev.x, prev.y, fmax(prev.z, zt) }, 1, 0, 0, "" }, b = { { g.p.x, g.p.y, fmax(g.p.z, zt) }, 1, 0, 0, "" }, c = { g.p, 1, 0, 0, "" };
            if (check_seg(prev, qp, &a, qa) || check_seg(a.p, qa, &b, qb) || check_seg(b.p, qb, &c, qc)) return -1;
            memcpy(qp, qc, sizeof qc); prev = c.p; continue;
        }
        if (r) return -1;
        memcpy(qp, q, sizeof q); prev = g.p;
    }
    return 0;
}

int arm_run(const seg_t *s, int n)
{
    static seg_t buf[64];
    double qp[4]; v3 prev = cur_pos; arm_ik(prev, qp); qp[0] = last_q[0];
    int m = 0;
    for (int i = 0; i < n; i++) {
        double q[4]; seg_t g = s[i];
        int r = check_seg(prev, qp, &g, q);
        if (r == 2 && !use_v1) {
            /* the swing rule: travel above SWING_Z instead - rise where we are, cross at height, go down at the target */
            double zt = SWING_Z + 0.05;
            seg_t a = { { prev.x, prev.y, fmax(prev.z, zt) }, arm_movetime(prev, (v3){ prev.x, prev.y, fmax(prev.z, zt) }, 0.8), 0, g.grip, "rise" };
            seg_t b = { { g.p.x, g.p.y, fmax(g.p.z, zt) }, g.dur, 0, g.grip, "cross_high" };
            seg_t c = { g.p, arm_movetime(b.p, g.p, 0.8), g.dwell, g.grip, g.tag };
            double qa[4], qb[4], qc[4];
            if (m + 3 > 64) return -1;
            int ra = check_seg(prev, qp, &a, qa); int rb = ra ? 1 : check_seg(a.p, qa, &b, qb); int rc = (ra || rb) ? 1 : check_seg(b.p, qb, &c, qc);
            if (ra || rb || rc) { if (ra == 1 || rb == 1 || rc == 1) run_fail++; else swing_viol++; return -1; }
            buf[m++] = a; buf[m++] = b; buf[m++] = c; memcpy(qp, qc, sizeof qc); prev = c.p; continue;
        }
        if (r == 1) { run_fail++; return -1; }
        if (r == 2) { swing_viol++; return -1; }
        if (m >= 64) return -1;
        buf[m++] = g; memcpy(qp, q, sizeof q); prev = g.p;
    }
    n = m;
    if (mode == ARM_NONE) { for (int i = 0; i < n; i++) model_s += buf[i].dur + buf[i].dwell; cur_pos = buf[n-1].p; grip = buf[n-1].grip; publish(cur_pos, grip); return 0; }
    while (sem_trywait(&done_sem) == 0) ;            /* drop stale posts */
    req_segs = buf; req_n = n;
    atomic_store_explicit(&req_flag, 1, memory_order_release);
    while (sem_wait(&done_sem) != 0) ;               /* EINTR: wait again */
    return 0;
}

v3 arm_pos(void) { double q[4]; v3 t; int g; arm_snapshot(q, &t, &g); return t; }

int arm_snapshot(double q[4], v3 *tool, int *g)
{
    unsigned a, b;
    do {
        a = atomic_load_explicit(&snap_seq, memory_order_acquire);
        memcpy(q, snap_q, sizeof snap_q); *tool = snap_tool; *g = snap_grip;
        b = atomic_load_explicit(&snap_seq, memory_order_acquire);
    } while (a != b || (a & 1));
    return atomic_load(&moving);
}

int arm_snapshot6(double q6[6], v3 *tool, int *g)
{
    double q[4]; int mv = arm_snapshot(q, tool, g);
    q6[0] = q[0]; q6[1] = q[1]; q6[2] = q[2]; q6[3] = q[3]; q6[4] = use_v1 ? 0 : roll_for(q[0]); q6[5] = tool_open;
    return mv;
}

void arm_loop_stats(uint64_t *ticks, double *p50, double *p99, double *mx, uint64_t *missed)
{
    *ticks = 0; *p50 = *p99 = *mx = 0; *missed = 0;
    if (mode == ARM_NONE) return;
    atomic_store_explicit(&swap_req, 1, memory_order_release);
    struct timespec ts = { 0, 1000000 };
    while (atomic_load_explicit(&swap_req, memory_order_acquire)) nanosleep(&ts, NULL);
    *ticks = c_ticks; *missed = c_missed; *mx = c_max;
    uint64_t acc = 0; int got50 = 0;
    for (int i = 0; i <= HBINS; i++) {
        acc += hcopy[i];
        double v = i < HFINE ? i : HFINE + (i - HFINE) * 1000.0 + 500.0;   /* bin -> microseconds */
        if (!got50 && acc * 2 >= c_ticks) { *p50 = v; got50 = 1; }
        if (acc * 100 >= c_ticks * 99) { *p99 = v; break; }
    }
}
