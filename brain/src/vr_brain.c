/* SPDX-License-Identifier: MIT
 * vr_brain.c - the Verra warehouse brain.
 *
 *  - floor map, stock totes in racks, orders -> order lines -> robot trips
 *  - collision-free routes: space-time A* over a reservation table (vr_plan.c)
 *  - one vr_robot process per robot, QNX native message passing (vr_ipc.c); a robot whose
 *    process dies is seen as a disconnect pulse, held as an obstacle, routed around, restarted
 *  - stop-for-a-person: robots near the human are stopped in the reply to their own status
 *    message (IPC thread), reaction time measured from the robot's two timestamps
 *  - picking cells: real vr_cell processes on the same channel, or --fake-cells p_fail
 *  - telemetry (UDP JSON to the hub), commands (UDP JSON from the hub), validated
 *
 * Two threads: the IPC thread answers every robot/cell message at once from published
 * per-robot plans; the main thread plans, dispatches and publishes. They share g_lock.
 */
#define _GNU_SOURCE
#include "vr_ipc.h"
#include "vr_plan.h"
#include "vr_robot_core.h"
#ifdef VR_FAST
#define FASTX(fast, real) (fast)      /* fast shift log: the slow-changing kinds less often (shift time) */
#else
#define FASTX(fast, real) (real)
#endif
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <netinet/in.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

/* ------------------------------------------------------------------ config */
static struct {
    int    robots, ncells, w, h;
    float  speed_mps, time_scale;
    int    fake_cells, cell_cap, lane_keep, stock, epoch; float hold_start_s; char reset_by[16]; float p_fail; float pick_s, load_s, manual_s, help_s, p_help;
    int    lines_target; float orders_per_min; int max_lines_per_order;
    unsigned seed;
    char   hub[64]; int cmd_port; char tel_file[320]; int intake_port; uint64_t vend; int batch_per_tote, auto_retry; double release_s; char schedule[320]; char skill_args[16][48]; int nskill_args;   /* fast simulation: telemetry to a file, cell/world telemetry in on intake_port */
    char   robot_bin[256]; int robot_prio, ipc_prio, main_prio;
    int    restart_delay_ms;
    char   target[24];
    float  duration_s;
    int    quiet;
    int    human_assist; float help_timeout_s;
    int    order_robots, batch, motion, selftest;
    float  robot_accel, arm_speed, stop_radius, turn_dps, v_eff; char grasp[8]; char scenario[24]; char map_path[320]; char kinds_path[320];
    char   summary_path[256];
} cfg;

#define R_TRIG   (cfg.stop_radius + 0.35f)   /* stop trigger radius: margin so none is ever inside 1.5 m */
#define R_RESUME (cfg.stop_radius + 0.85f)
#define R_ZONE   (cfg.stop_radius + 0.85f)   /* no new plans through this disc */
#define CONTACT_M 0.70f                       /* contact: robot centres closer than 0.70 m (normal minimum is one cell, 0.75 m) */
#define MAX_LINES  100000
#define MAX_ORDERS 30000
#define MAX_TOTES  4096
#define LANE_N (LANE_Q + 1)  /* queue cells + dock */
#define BATCH_PER_TOTE (cfg.batch_per_tote)   /* waiting lines one fetched tote serves per visit (--batch-per-tote, default 6) */
#define ORDER_ROBOTS 2     /* per cell: one at the O dock filling, one bringing the next empty tote (3 measured no better) */
#define CELL_COMMIT LANE_N /* lines per cell in flight = what its lane holds: no robot fetches a tote it cannot queue */

static uint64_t T0, TICK_NS;
static inline int64_t tick_of(uint64_t ns) { return ns < T0 ? 0 : (int64_t)((ns - T0) / TICK_NS); }
static inline uint64_t tick_ns(int64_t t) { return T0 + (uint64_t)t * TICK_NS; }

static vr_map_t g_map;
static vr_res_t g_res;
static vr_plan_stats_t g_ps;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  g_cond = PTHREAD_COND_INITIALIZER;
static volatile sig_atomic_t g_stop;
static vr_srv_t *g_srv;

static uint64_t rng_s = 88172645463325252ull;
static double frand(void) { rng_s ^= rng_s << 13; rng_s ^= rng_s >> 7; rng_s ^= rng_s << 17; return (rng_s >> 11) * (1.0 / 9007199254740992.0); }

/* ------------------------------------------------------------------ robots */
enum { TK_IDLE = 0, TK_LINE, TK_ORDER, TK_REPL };   /* TK_REPL: carries a low stock tote to the receiving dock, waits for the refill, brings it back */   /* TK_ORDER: carries the cell's order tote (sits at the O dock while it fills) */
enum { PH_NONE = 0, PH_TO_RACK, PH_LOAD, PH_TO_CELL, PH_PICK, PH_TO_MANUAL, PH_MANUAL, PH_RETURN, PH_UNLOAD,
       PH_GET_EMPTY, PH_EMPTY_LOAD, PH_TO_ODOCK, PH_AT_ODOCK, PH_TO_X, PH_XCHG };
enum { HOLD_NONE = 0, HOLD_PERSON, HOLD_DOWN, HOLD_LAG, HOLD_OP };   /* HOLD_OP: operator's hold command */   /* HOLD_LAG: robot fell behind its plan; re-synced from where it is */

#define WP_MAX (6 * PLAN_MAX + 64)   /* waypoints: the planned steps, finely sampled where the robot accelerates or brakes */
typedef struct {               /* published by main, read by IPC thread */
    int      hold;             /* HOLD_* */
    int      nwp;
    float    wx[WP_MAX], wy[WP_MAX];
    uint64_t wt[WP_MAX];
    int      end_action;
    float    hx, hy;
    int      tote;
    int      quit;
} pub_t;

typedef struct {               /* written by IPC thread */
    long     conn; int connected;
    float    x, y, h; int rstate; uint64_t t_ns, rx_ns; uint32_t late_us;
    uint64_t msgs;
    int      pstop; float px, py; uint64_t trig_tns, trig_rx; int confirm_wait;
    int      ev_up, ev_gone; uint64_t up_ns, gone_ns;
    int      cur_action;
    vr_robot_status_t last_st; vr_robot_cmd_t last_cmd;   /* the real messages, for `brain watch` */
    int      sep_hold, sep_events, sep_by, lease_events, lease_flag;
    int      pid; uint64_t msgs_prev;
    float    mx, my, mh, mv; uint64_t mt; int mstate;   /* last motion sample (>= 50 ms apart) */
} ipcr_t;

typedef struct {
    int      id; pid_t pid; int alive;            /* alive = process connected */
    vr_path_t path;                               /* current plan; path.c[path.n] = where it parks */
    int      ovr; float ox, oy; uint64_t ostart;  /* first segment starts at this pose/time */
    int      hold, hold_a, hold_b; float hx, hy; uint64_t hold_t0;
    int      end_action, tote;
    int      task, phase, line, cell, goal, service;
    uint64_t busy_until;
    int64_t  next_try;
    int      fails;
    int      pocket;
    uint64_t kill_ns, respawn_at, down_ns; int killed_by_cmd, down_ms, detour_for, kill_issued;   /* kill_issued: the brain sent this kill (detect time is measured only then) */
    int      dirty;
    int64_t  escape_try;
    int      lane_wait;
    double   detect_ms;
    int      park_req, parked_op, nrestarts; uint64_t up_since, last_cmd_ns;
    int      xlane;                                 /* which outbound dock this order-tote robot uses */
    int      pend_tote, load_cell;                  /* v2.1: tote being loaded during the dwell, where */
    int      repl_ti;                               /* TK_REPL: index of the tote being replenished */
    int      retry, visit_picks, visit_flag; uint64_t visit_t0, qwait_t0, visit_last;   /* this tote's visit at its arm; queue wait start */
} robot_t;

static robot_t r_[VR_MAX_ROBOTS];
static int at_cell(const robot_t *r, int c);
static pub_t   pub_[VR_MAX_ROBOTS];
static ipcr_t  ip_[VR_MAX_ROBOTS];
static int16_t pocket_owner[MAP_MAXC];

/* ------------------------------------------------------------------ stock, orders */
typedef struct { int id, sku, slot, where, owner, reserved, stock, shelf, shelf_arm; uint64_t shelved; char shelf_skill[24]; } tote_t;  /* stock: items left (-1 = endless) */  /* where: 0 rack 1 robot 2 bin dock 3 order dock 4 manual 5 outbound */
static tote_t totes[MAX_TOTES]; static int ntotes;
static int    next_order_tote = 5000;
static int    totes_dirty = 1;
static struct { int tote; uint64_t t; int dock; } shipped[12]; static int nshipped;   /* order totes delivered to outbound */

typedef struct { int order, idx, sku, state, robot, cell, tote, otote, rtote1, rarm1; uint64_t t_new, t_done; } line_t;   /* rtote1: retry of shelved tote (index + 1) */ /* state 0 pending 1 assigned 2 done 3 manual */
static int repl_on = 0;            /* --replenish: robots carry low stock totes to the receiving dock and back full; the floor keeps working */
static int repl_below = 30;        /* --repl-below N: a SKU is replenished when its pickable items fall under N */
static int repl_max = 4;           /* --repl-robots N: most robots on replenishment at once */
static double repl_dwell_s = 20.0;
static int repl_keep = 0;          /* --repl-keep N: never take a tote with items if that leaves its SKU under N pickable items elsewhere (0 = off) */ /* --repl-dwell S: refill time at the receiving dock */
static void world_send(const char *msg);
static int restock_draining; static uint64_t restock_drain_until;   /* --restock-finish: no new lines, robots finish the lines in work, then drive home */
typedef struct { int id, first, n, left, unshipped, exceptions; uint64_t t_new; } order_t;
static line_t lines[MAX_LINES]; static int nlines, line_head;
static order_t orders[MAX_ORDERS]; static int norders;

/* ------------------------------------------------------------------ cells */
typedef struct {
    int      state, order_tote, slots, committed, order_robot, n_order_robots;
    int      task, robot, line, layer, l2_tries, help_req, help_by_scripted;
    uint64_t t_next, help_t0, help_answer_at;
    int      help_answered; float help_x, help_y; char help_by[12];
    /* real cell */
    int      real_connected; long conn; vr_cell_status_t st; vr_cell_cmd_t cmd; int st_new;
    int      last_done_task;
    int      f_dt, f_ds, f_dl, f_model_task; uint64_t f_model_ns;   /* fast build: a finished pick waits here until its arm time has passed */
    int      done_task, done_state, done_layer;   /* latched by the IPC thread */
    int      paused; char tool[12];                 /* operator: no new work / forced tool for the next picks */
    int      pid; uint64_t msgs, msgs_prev; uint64_t last_rx;
    uint64_t task_t0;
    int      stale_acks;
} cell_t;
static cell_t cells[VR_MAX_CELLS];
static int task_seq = 1, help_seq = 1;

/* ------------------------------------------------------------------ metrics */
static struct {
    int lines_done, lines_manual, orders_done, restarts, collisions, help_open, layer[4];
    int resyncs, batched; float min_sep, min_sep_reported, min_sep_sec; int violations, deadlock_waits; double status_age_max_ms; int sep_stops, lease_holds, person_stops; double last_react_ms; int rack_turns, pocket_turns, rack_turn_by[VR_MAX_ROBOTS];
    double cell_busy_s, cell_s, robot_busy_s, robot_s, robot_carry_s;
    uint64_t t_first_line;
    uint64_t lines_ring_t[4096]; int lines_ring_n;
} M;
#define NSAMP 8192
typedef struct { double v[NSAMP]; int n; } samp_t;
static samp_t s_react_ms, s_detect_reply_us, s_kill_detect_ms, s_kill_back_ms;
static uint64_t late_hist[64]; static uint64_t late_total; static uint32_t late_max_us;
static uint64_t late_over_period;
static float mot_v_max, mot_a_max, mot_w_max;          /* speed, acceleration, turn rate reached, from the robots' own poses */                        /* robot cycles that woke a full period (10 ms) or more late */
static double late_res[NSAMP]; static int late_res_n; static uint64_t late_rng = 0x9E3779B97F4A7C15ull;   /* exact reservoir, IPC thread */
static void samp_add(samp_t *s, double v) { if (s->n < NSAMP) s->v[s->n++] = v; else s->v[(int)(frand() * NSAMP)] = v; }
static int dcmp(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }
static void samp_q(samp_t *s, double *p50, double *p99, double *mx)
{
    *p50 = *p99 = *mx = 0;
    if (!s->n) return;
    double *c = malloc(sizeof(double) * (size_t)s->n);
    memcpy(c, s->v, sizeof(double) * (size_t)s->n);
    qsort(c, (size_t)s->n, sizeof(double), dcmp);
    *p50 = c[s->n / 2]; *p99 = c[(int)((s->n - 1) * 0.99)]; *mx = c[s->n - 1];
    free(c);
}

/* ------------------------------------------------------------------ person */
static struct {
    float px[16], py[16]; int npath;   /* mode 2: walk this polyline (metres) back and forth */
    unsigned pause_mask; float pause_s; uint64_t pause_until; float heading;   /* pause at marked vertices */
    int on, mode;          /* mode 0 patrol, 1 goto, 2 path */
    float s, dir, target;  /* position along the walkway, in walkway-cell units */
    float x, y, vx, vy;
    uint64_t t_pub;
} P;

/* ------------------------------------------------------------------ telemetry */
static int tel_fd = -1;
static FILE *g_telf;      /* --tel-file: telemetry lines to a file (fast simulation), stamped in shift time */
static struct sockaddr_in tel_addr;
static uint64_t tel_sent;
static char tb[1400]; static int tl;

static void tel_begin(const char *src, const char *kind, uint64_t t)
{
    tl = snprintf(tb, sizeof tb, "{\"t\":%llu,\"src\":\"%s\",\"k\":\"%s\"", (unsigned long long)t, src, kind);
}
static void tadd(const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    if (tl < (int)sizeof tb) tl += vsnprintf(tb + tl, sizeof tb - (size_t)tl, fmt, ap);
    va_end(ap);
}
#define TEL_MAX 1300
static int tel_max_seen; static char tel_max_kind[24]; static int tel_too_long;
static void tel_end(void)
{
    tadd("}");
    char kind[24] = "?";
    { const char *k = strstr(tb, "\"k\":\""); if (k) { k += 5; int i = 0; while (k[i] && k[i] != '"' && i < 23) { kind[i] = k[i]; i++; } kind[i] = 0; } }
    if (tl > tel_max_seen) { tel_max_seen = tl; snprintf(tel_max_kind, sizeof tel_max_kind, "%s", kind); }
    if (tl > TEL_MAX || tl >= (int)sizeof tb - 1) {
        /* never dropped silently: say so in the telemetry itself, so the page can show it */
        int bytes = tl;
        tel_too_long++;
        fprintf(stderr, "brain: telemetry datagram too long (%d B), not sent: %.60s\n", bytes, tb);
        char e[200];
        int n = snprintf(e, sizeof e, "{\"t\":%llu,\"src\":\"brain\",\"k\":\"error\",\"what\":\"datagram too long\",\"kind\":\"%s\",\"bytes\":%d}",
                         (unsigned long long)vr_now_ns(), kind, bytes);
        if (tel_fd >= 0) sendto(tel_fd, e, (size_t)n, 0, (struct sockaddr *)&tel_addr, sizeof tel_addr);
        return;
    }
    if (g_telf) { fwrite(tb, 1, (size_t)tl, g_telf); fputc('\n', g_telf); }
    else if (tel_fd >= 0) sendto(tel_fd, tb, (size_t)tl, 0, (struct sockaddr *)&tel_addr, sizeof tel_addr);
    tel_sent++;
}
static void logf_(const char *fmt, ...)
{
    if (cfg.quiet > 1) return;
    va_list ap; va_start(ap, fmt);
    fprintf(stderr, "[brain %9.3f] ", (vr_now_ns() - T0) / 1e9);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}

/* brain trace: one plain sentence per decision about a robot, from the code that made it (v1.8) */
static void trace(int robot, const char *ev, const char *region, const char *fmt, ...)
{
    char why[160];
    va_list ap; va_start(ap, fmt); vsnprintf(why, sizeof why, fmt, ap); va_end(ap);
    why[119] = 0;
    for (char *q = why; *q; q++) if (*q == '"' || *q == '\\') *q = '\'';
    tel_begin("brain", "trace", vr_now_ns());
    tadd(",\"robot\":%d,\"ev\":\"%s\",\"why\":\"%s\",\"region\":\"%s\"", robot, ev, why, region);
    tel_end();
}

/* ================================================================== IPC thread */
static float person_dist(float x, float y, uint64_t now)
{
    float dt = (float)((double)(int64_t)(now - P.t_pub) / 1e9);
    if (dt < 0) dt = 0;
    if (dt > 0.1f) dt = 0.1f;
    float px = P.x + P.vx * dt, py = P.y + P.vy * dt;
    return hypotf(x - px, y - py);
}

/* the default walk: from the main road beside three arms' lanes, along the road past their entrances, a 3 s
 * stop at the road between two lanes, across the picking zone between those lanes, a 3 s stop beside the
 * arms, on to the far road; then back the same way */
static int person_auto_path(void)
{
    int nc = g_map.ncells, idx[8], n = 0;
    if (nc < 2) return 0;
    for (int k = 0; k < nc && k < 8; k++) idx[n++] = k;
    float ent_x[8], ent_y[8], dk_x[8], dk_y[8], far_x[8], far_y[8];
    for (int k = 0; k < n; k++) {
        int e = g_map.cell[k].lane_in;                 /* the lane's first (farthest) queue cell */
        int fo = g_map.cell[k].odock;                  /* order-dock lane, from the other side */
        for (int j = 0; j < LANE_Q; j++) if (g_map.cell[k].oq[j] >= 0) { fo = g_map.cell[k].oq[j]; break; }
        ent_x[k] = cx(&g_map, e); ent_y[k] = cy(&g_map, e); far_x[k] = cx(&g_map, fo); far_y[k] = cy(&g_map, fo);
        dk_x[k] = cx(&g_map, g_map.cell[k].dock); dk_y[k] = cy(&g_map, g_map.cell[k].dock);
    }
    float ux = dk_x[0] - ent_x[0], uy = dk_y[0] - ent_y[0], ul = hypotf(ux, uy);
    if (ul < 0.1f) return 0;
    ux /= ul; uy /= ul;
    float nx = -uy, ny = ux;                       /* across the lanes */
    for (int a = 0; a < n; a++) for (int b = a + 1; b < n; b++)   /* sort arms across the lanes */
        if (dk_x[idx[b]] * nx + dk_y[idx[b]] * ny < dk_x[idx[a]] * nx + dk_y[idx[a]] * ny) { int t = idx[a]; idx[a] = idx[b]; idx[b] = t; }
    int m = n / 2; if (m < 1) m = 1;
    int h = m >= 2 ? idx[m - 2] : idx[m - 1], i = idx[m - 1], j = idx[m];
    float road = 1.1f;                             /* the main road is 1.5 cells before the lane entrances */
    float W = g_map.w * VR_CELL_M, H = g_map.h * VR_CELL_M;
    float gx = 0.5f * (ent_x[i] + ent_x[j]) - ux * road, gy = 0.5f * (ent_y[i] + ent_y[j]) - uy * road;   /* road, between lanes i and j */
    float sp = (dk_x[j] - dk_x[i]) * nx + (dk_y[j] - dk_y[i]) * ny;   /* lane spacing */
    float ax = ent_x[h] - ux * road - nx * 0.5f * sp, ay = ent_y[h] - uy * road - ny * 0.5f * sp;   /* road, before lane h */
    float bx = 0.5f * (dk_x[i] + dk_x[j]), by = 0.5f * (dk_y[i] + dk_y[j]);                         /* beside the arms */
    float far = (0.5f * (far_x[i] + far_x[j]) - bx) * ux + (0.5f * (far_y[i] + far_y[j]) - by) * uy;
    if (far < 0.75f) far = 0.75f;
    float fx = bx + ux * (far + road), fy = by + uy * (far + road);                               /* far road */
    float pts[4][2] = { { ax, ay }, { gx, gy }, { bx, by }, { fx, fy } };
    for (int k = 0; k < 4; k++) {
        if (pts[k][0] < 0.4f) pts[k][0] = 0.4f; if (pts[k][0] > W - 0.4f) pts[k][0] = W - 0.4f;
        if (pts[k][1] < 0.4f) pts[k][1] = 0.4f; if (pts[k][1] > H - 0.4f) pts[k][1] = H - 0.4f;
        P.px[k] = pts[k][0]; P.py[k] = pts[k][1];
    }
    P.npath = 4; P.pause_mask = (1u << 1) | (1u << 2); P.pause_s = 3.0f;
    logf_("person: auto path past arms %d %d %d: (%.1f,%.1f) (%.1f,%.1f) stop 3 s (%.1f,%.1f) stop 3 s (%.1f,%.1f)",
          h, i, j, P.px[0], P.py[0], P.px[1], P.py[1], P.px[2], P.py[2], P.px[3], P.py[3]);
    return 1;
}

/*@region brain.reply*/
/* the reply to every robot status: the segment of its published plan that covers `now` */
static void fill_robot_cmd(int id, uint64_t now, vr_robot_cmd_t *c)
{
    pub_t *p = &pub_[id];
    ipcr_t *ip = &ip_[id];
    memset(c, 0, sizeof *c);
    c->magic = VR_MAGIC_CMD;
    c->tote = p->tote;
    c->quit = p->quit;
    if (ip->pstop) { c->action = VR_R_STOPPED_PERSON; c->fx = c->tx = ip->px; c->fy = c->ty = ip->py; c->seg_start_ns = now; return; }
    if (p->hold) { c->action = p->hold == HOLD_PERSON ? VR_R_STOPPED_PERSON : VR_R_WAITING; c->fx = c->tx = p->hx; c->fy = c->ty = p->hy; c->seg_start_ns = now; return; }
    if (p->nwp <= 0) { c->action = p->end_action; c->fx = c->tx = ip->x; c->fy = c->ty = ip->y; c->seg_start_ns = now; return; }
    if (now < p->wt[0]) { c->action = VR_R_WAITING; c->fx = c->tx = p->wx[0]; c->fy = c->ty = p->wy[0]; c->seg_start_ns = now; return; }
    int lo = 0, hi = p->nwp - 1;
    if (now >= p->wt[hi]) { c->action = p->end_action; c->fx = c->tx = p->wx[hi]; c->fy = c->ty = p->wy[hi]; c->seg_start_ns = now; return; }
    while (hi - lo > 1) { int mid = (lo + hi) / 2; if (p->wt[mid] <= now) lo = mid; else hi = mid; }
    c->fx = p->wx[lo]; c->fy = p->wy[lo]; c->tx = p->wx[lo + 1]; c->ty = p->wy[lo + 1];
    c->seg_start_ns = p->wt[lo]; c->seg_dur_ns = p->wt[lo + 1] - p->wt[lo];
    c->action = (c->fx != c->tx || c->fy != c->ty) ? VR_R_MOVING : VR_R_WAITING;
}

/*@end*/

/*@region brain.separation*/
/* Reactive separation, independent of the plan (contract v1.9): before a MOVING reply, the rest of the robot's
 * segment (its reported pose -> segment end) must be clear of every other robot's reported pose by SEP_M.
 * Only robots ahead count; of two robots heading for the same cell, the one nearer to it goes first.
 * Returns the blocking robot or -1. Runs in the IPC thread under g_lock, O(N) per message. */
#define SEP_M 0.72f                           /* just under one cell: a robot beside the path (0.75 m) is not in the way */
static int sep_blocker(int id, const vr_robot_cmd_t *c)
{
    float px = ip_[id].x, py = ip_[id].y, tx = c->tx, ty = c->ty;
    float dx = tx - px, dy = ty - py, L2 = dx * dx + dy * dy;
    if (L2 < 1e-8f) return -1;
    float dpt = sqrtf(L2);
    for (int j = 0; j < cfg.robots; j++) {
        if (j == id || !ip_[j].msgs) continue;
        float qx = ip_[j].x, qy = ip_[j].y;
        if (fabsf(qx - px) > 1.2f || fabsf(qy - py) > 1.2f) continue;
        float ax = qx - px, ay = qy - py;
        if (ax * dx + ay * dy <= 0) continue;                         /* behind or beside: not in the way */
        float u = (ax * dx + ay * dy) / L2; if (u > 1) u = 1;
        float ex = px + dx * u - qx, ey = py + dy * u - qy;
        if (ex * ex + ey * ey >= SEP_M * SEP_M) continue;
        const vr_robot_cmd_t *cj = &ip_[j].last_cmd;
        if (cj->action == VR_R_MOVING && fabsf(cj->tx - tx) < 0.01f && fabsf(cj->ty - ty) < 0.01f &&
            hypotf(qx - tx, qy - ty) > dpt) continue;                 /* same target, I am nearer: I go first */
        return j;
    }
    return -1;
}
/*@end*/

/* one robot status in, its command out (the IPC thread on the floor; the fast-shift loop calls it directly) */
static void on_robot_status(const vr_robot_status_t *s, uint64_t now, int conn, int pid, vr_robot_cmd_t *out)
{
        pthread_mutex_lock(&g_lock);
        ipcr_t *ip = &ip_[s->id];
        int wake = 0;
        if (!ip->connected || ip->conn != conn) { ip->conn = conn; ip->connected = 1; ip->ev_up = 1; ip->up_ns = now; wake = 1; }
        ip->x = s->x; ip->y = s->y; ip->h = s->heading; ip->rstate = s->state; ip->t_ns = s->t_ns; ip->rx_ns = now;
        ip->late_us = s->late_us; ip->msgs++; ip->pid = pid;
        if (s->t_ns - ip->mt >= 50000000ull) {
            double dts = (double)(s->t_ns - ip->mt) / 1e9;
            if (ip->mt && dts < 0.2 && s->state == VR_R_MOVING && ip->mstate == VR_R_MOVING) {   /* normal driving only; safety stops counted apart */
                float v = hypotf(s->x - ip->mx, s->y - ip->my) / (float)dts;
                float dh = s->heading - ip->mh; while (dh > M_PI) dh -= 2 * M_PI; while (dh < -M_PI) dh += 2 * M_PI;
                float w = fabsf(dh) / (float)dts * 180.0f / (float)M_PI;
                float acc = fabsf(v - ip->mv) / (float)dts;
                if (v > mot_v_max) mot_v_max = v;
                if (acc > mot_a_max && acc < 50) { mot_a_max = acc;
                    if (getenv("VR_MOTION_DEBUG")) fprintf(stderr, "amax %.2f robot %d v %.2f->%.2f dt %.3f state %d->%d pos (%.3f,%.3f)\n", acc, s->id, ip->mv, v, dts, ip->mstate, s->state, s->x, s->y); }
                if (w > mot_w_max) mot_w_max = w;
                ip->mv = v;
            } else ip->mv = 0;
            ip->mx = s->x; ip->my = s->y; ip->mh = s->heading; ip->mt = s->t_ns; ip->mstate = s->state;
        }
        late_total++;
        { uint32_t v = s->late_us; int b = 0; while (v) { b++; v >>= 1; } late_hist[b]++; if (s->late_us > late_max_us) late_max_us = s->late_us; }
        if (s->late_us >= 1000000 / VR_ROBOT_HZ) late_over_period++;
        if (late_res_n < NSAMP) late_res[late_res_n++] = s->late_us;
        else { late_rng ^= late_rng << 13; late_rng ^= late_rng >> 7; late_rng ^= late_rng << 17;
               uint64_t k = late_rng % late_total; if (k < NSAMP) late_res[k] = s->late_us; }
        if (ip->confirm_wait && s->state == VR_R_STOPPED_PERSON) {
            samp_add(&s_react_ms, (double)(int64_t)(s->t_ns - ip->trig_tns) / 1e6);
            M.last_react_ms = (double)(int64_t)(s->t_ns - ip->trig_tns) / 1e6;
            ip->confirm_wait = 0;
        }
        /*@region brain.person_stop*/
        if (P.on && !ip->pstop && person_dist(s->x, s->y, now) < R_TRIG) {
            ip->pstop = 1; ip->px = s->x; ip->py = s->y; ip->trig_tns = s->t_ns; ip->trig_rx = now; ip->confirm_wait = 1;
            wake = 1;
        }
        /*@end*/
        if (ip->last_cmd.action == VR_R_MOVING && s->state == VR_R_WAITING && !ip->pstop) { if (!ip->lease_flag) { ip->lease_events++; ip->lease_flag = 1; } }
        else ip->lease_flag = 0;
        fill_robot_cmd(s->id, now, out);
        if (out->action == VR_R_MOVING) {
            int b = sep_blocker(s->id, out);
            if (b >= 0) {
                if (!ip->sep_hold) { ip->sep_events++; ip->sep_by = b; }
                ip->sep_hold = 1;
                out->action = VR_R_WAITING; out->fx = out->tx = s->x; out->fy = out->ty = s->y; out->seg_start_ns = now; out->seg_dur_ns = 0;
            } else ip->sep_hold = 0;
        } else ip->sep_hold = 0;
        ip->cur_action = out->action;
        ip->last_st = *s; ip->last_cmd = *out;
        if (ip->confirm_wait && ip->trig_rx == now) samp_add(&s_detect_reply_us, (double)(vr_now_ns() - now) / 1e3);
        pthread_mutex_unlock(&g_lock);
    if (wake) pthread_cond_signal(&g_cond);
}

static void *ipc_thread(void *arg)
{
    (void)arg;
    if (cfg.ipc_prio > 0) {
        struct sched_param sp = { .sched_priority = cfg.ipc_prio };
        if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) != 0) fprintf(stderr, "brain: ipc thread SCHED_FIFO refused\n");
    }
    while (!g_stop) {
        vr_ev_t ev;
        int k = vr_srv_wait(g_srv, &ev, 100);
        if (k == VR_EV_ROBOT) {
            vr_robot_status_t *s = &ev.u.r;
            vr_robot_cmd_t cmd;
            if (s->id < 0 || s->id >= cfg.robots) { memset(&cmd, 0, sizeof cmd); cmd.magic = VR_MAGIC_CMD; cmd.quit = 1; vr_srv_reply(g_srv, &ev, &cmd, sizeof cmd); continue; }
            on_robot_status(s, ev.rx_ns, ev.conn, ev.pid, &cmd);
            vr_srv_reply(g_srv, &ev, &cmd, sizeof cmd);
        } else if (k == VR_EV_CELL) {
            vr_cell_status_t *s = &ev.u.c;
            vr_cell_cmd_t cmd;
            memset(&cmd, 0, sizeof cmd); cmd.magic = VR_MAGIC_CMD;
            if (s->cell < 0 || s->cell >= cfg.ncells || cfg.fake_cells) { cmd.action = VR_A_QUIT; vr_srv_reply(g_srv, &ev, &cmd, sizeof cmd); continue; }
            pthread_mutex_lock(&g_lock);
            cell_t *c = &cells[s->cell];
            if (!c->real_connected || c->conn != ev.conn) { c->real_connected = 1; c->conn = ev.conn; }
            c->st = *s; c->st_new = 1; c->pid = ev.pid; c->msgs++; c->last_rx = ev.rx_ns;
            int stale = 0;
            if ((s->state == VR_C_DONE_OK || s->state == VR_C_DONE_FAIL) && c->cmd.action == VR_A_PICK && s->task == c->cmd.task) {
                c->done_task = s->task; c->done_state = s->state; c->done_layer = s->layer;   /* latched for main */
                c->cmd.action = VR_A_NONE;                                                   /* ack in this reply */
            } else if ((s->state == VR_C_DONE_OK || s->state == VR_C_DONE_FAIL) && s->task != c->cmd.task) {
                stale = 1;      /* a task this brain never gave (e.g. from before a restart): acknowledge it so the cell goes IDLE */
                c->stale_acks++;
            }
            cmd = c->cmd;
            if (stale) { cmd.action = VR_A_NONE; cmd.task = s->task; }
            pthread_mutex_unlock(&g_lock);
            vr_srv_reply(g_srv, &ev, &cmd, sizeof cmd);
            pthread_cond_signal(&g_cond);
        } else if (k == VR_EV_GONE) {
            pthread_mutex_lock(&g_lock);
            for (int i = 0; i < cfg.robots; i++)
                if (ip_[i].connected && ip_[i].conn == ev.conn) { ip_[i].connected = 0; ip_[i].ev_gone = 1; ip_[i].gone_ns = ev.rx_ns; ip_[i].pstop = 0; ip_[i].confirm_wait = 0; }
            for (int i = 0; i < cfg.ncells; i++)
                if (cells[i].real_connected && cells[i].conn == ev.conn) cells[i].real_connected = 0;
            pthread_mutex_unlock(&g_lock);
            pthread_cond_signal(&g_cond);
        } else if (k < 0) {
            usleep(1000);
        }
    }
    return NULL;
}

/* ================================================================== main-thread helpers */
static const float FACE_DX[4] = {1, 0, -1, 0}, FACE_DY[4] = {0, 1, 0, -1};
/* position along step i at normalised time tau (0..1), following the step's motion profile */
static float prof_frac(int prof, double tau)
{
    if (tau < 0) tau = 0;
    if (tau > 1) tau = 1;
    switch (prof) {
    case PROF_ACCEL: return (float)(tau * tau);                          /* 0 -> cruise speed, constant acceleration */
    case PROF_DECEL: return (float)(2 * tau - tau * tau);                /* cruise speed -> 0, constant braking */
    case PROF_STARTSTOP: return (float)(tau < 0.5 ? 2 * tau * tau : 1 - 2 * (1 - tau) * (1 - tau));
    case PROF_WAIT: case PROF_TURN: return 0.0f;
    default: return (float)tau;                                          /* cruise */
    }
}
static void step_ends(const robot_t *r, int i, float *x0, float *y0, float *x1, float *y1, uint64_t *t0, uint64_t *t1)
{
    const vr_path_t *p = &r->path;
    *x0 = (i == 0 && r->ovr) ? r->ox : cx(&g_map, p->c[i]); *y0 = (i == 0 && r->ovr) ? r->oy : cy(&g_map, p->c[i]);
    *x1 = cx(&g_map, p->c[i + 1]); *y1 = cy(&g_map, p->c[i + 1]);
    *t0 = (i == 0 && r->ovr) ? r->ostart : tick_ns(p->s[i]); *t1 = tick_ns(p->s[i + 1]);
}

static void publish(robot_t *r)
{
    static pub_t tmp;
    tmp.hold = r->hold; tmp.end_action = r->end_action; tmp.hx = r->hx; tmp.hy = r->hy; tmp.tote = r->tote; tmp.quit = 0;
    const vr_path_t *p = &r->path;
    int n = 0;
    float x0, y0, x1, y1; uint64_t t0, t1;
    if (p->n == 0) { tmp.wx[0] = r->ovr ? r->ox : cx(&g_map, p->c[0]); tmp.wy[0] = r->ovr ? r->oy : cy(&g_map, p->c[0]); tmp.wt[0] = tick_ns(p->s[0]); n = 1; }
    for (int i = 0; i < p->n && n < WP_MAX - 12; i++) {
        step_ends(r, i, &x0, &y0, &x1, &y1, &t0, &t1);
        if (i == 0) { tmp.wx[n] = x0; tmp.wy[n] = y0; tmp.wt[n] = t0; n++; }
        int prof = p->prof[i];
        if (prof == PROF_ACCEL || prof == PROF_DECEL || prof == PROF_STARTSTOP) {
            int sub = 10 * (int)(p->s[i + 1] - p->s[i]);   /* 20 Hz samples along the curve ... */
            int maxsub = (int)((double)(t1 - t0) / 25e6);    /* ... but never closer than 25 ms (2.5 robot cycles) */
            if (sub > maxsub) sub = maxsub < 1 ? 1 : maxsub;
            for (int k = 1; k < sub && n < WP_MAX - 4; k++) {
                double tau = (double)k / sub; float f = prof_frac(prof, tau);
                tmp.wx[n] = x0 + (x1 - x0) * f; tmp.wy[n] = y0 + (y1 - y0) * f; tmp.wt[n] = t0 + (uint64_t)((t1 - t0) * tau); n++;
            }
        }
        if (prof == PROF_TURN) {
            /* turn in place: stay put, but point 1 mm towards the new heading so the robot turns to it now */
            int fz = p->face[i + 1] & 3;
            tmp.wx[n] = x0 + 0.001f * FACE_DX[fz]; tmp.wy[n] = y0 + 0.001f * FACE_DY[fz];
        } else { tmp.wx[n] = x1; tmp.wy[n] = y1; }
        tmp.wt[n] = t1; n++;
    }
    tmp.nwp = n;
    pthread_mutex_lock(&g_lock);
    pub_t *pp = &pub_[r->id];
    pp->hold = tmp.hold; pp->end_action = tmp.end_action; pp->hx = tmp.hx; pp->hy = tmp.hy; pp->tote = tmp.tote;
    memcpy(pp->wx, tmp.wx, sizeof(float) * (size_t)n);
    memcpy(pp->wy, tmp.wy, sizeof(float) * (size_t)n);
    memcpy(pp->wt, tmp.wt, sizeof(uint64_t) * (size_t)n);
    pp->nwp = n;
    pthread_mutex_unlock(&g_lock);
    r->dirty = 0;
}

static int path_end(const robot_t *r) { return r->path.c[r->path.n]; }
static int path_done(const robot_t *r, int64_t now_tick) { return now_tick + 1 >= r->path.s[r->path.n]; }

/* cells occupied by robot r during tick t */
static void cells_at(const robot_t *r, int64_t t, int *a, int *b)
{
    const vr_path_t *p = &r->path;
    if (t < p->s[0]) { *a = *b = p->c[0]; return; }
    for (int i = 0; i < p->n; i++) if (t >= p->s[i] && t < p->s[i + 1]) { *a = p->c[i]; *b = p->c[i + 1]; return; }
    *a = *b = p->c[p->n];
}

/* cut robot r's plan at the first step boundary in [kk, limit tick] where it may safely park
 * (nobody else parks there or passes there later); returns 1 if cut, 0 if no safe spot */
/*@region brain.replan*/
static int truncate_safe(robot_t *r, int64_t kk, int64_t limit, int64_t now_tick)
{
    vr_path_t *p = &r->path;
    for (int j = 0; j < p->n; j++) {
        if (p->s[j] < kk) continue;
        if (p->s[j] > limit) break;
        if (j > 0 && !prof_ends_at_rest(p->prof[j - 1])) continue;     /* a robot at speed cannot stop on the spot */
        int c = p->c[j];
        if (!res_can_park(&g_res, c, p->s[j], r->id, now_tick)) continue;
        /* our own later steps through c are dropped with the rest of the path */
        res_drop_path(&g_res, p, r->id, p->s[j]);
        p->n = j;
        res_park(&g_res, c, p->s[j], r->id);
        r->dirty = 1;
        return 1;
    }
    return 0;
}
/*@end*/
static void truncate_at(robot_t *r, int64_t kk) { truncate_safe(r, kk, INT64_MAX, kk - 1); }

/* every other robot planning through cells a/b at or after tick kk is stopped short of them */
static int g_unavoidable;
/*@region brain.replan*/
/* v2.1 kill on the road: what the others did about a robot standing dead (one event at a time) */
static struct { int victim, active, replanned, around, waited, contacts0; double max_wait_s; float min_sep; uint64_t t0; } DT = { -1 };
static int lane_cell(int c);
static int dist_ok_without(int from, int to, int blocked, int blocked2)   /* can `from` reach `to` avoiding both cells? (BFS on the one-way roads) */
{
    static int q[MAP_MAXC]; static uint8_t seen[MAP_MAXC];
    if (from == blocked || to == blocked || from == blocked2 || to == blocked2) return 0;
    memset(seen, 0, (size_t)(g_map.w * g_map.h));
    int h = 0, t = 0; q[t++] = from; seen[from] = 1;
    static const int DXX[9] = { 0, 1, 0, 0, -1, 0, 0, 0, 0 }, DYY[9] = { 0, 0, 1, 0, 0, 0, 0, 0, -1 };
    while (h < t) {
        int c = q[h++];
        if (c == to) return 1;
        for (int bit = 1; bit <= 8; bit <<= 1) {
            if (!(g_map.dirs[c] & bit)) continue;
            int x = c % g_map.w + DXX[bit], y = c / g_map.w + DYY[bit];
            if (x < 0 || y < 0 || x >= g_map.w || y >= g_map.h) continue;
            int n = y * g_map.w + x;
            if (n == blocked || n == blocked2 || seen[n]) continue;
            if (n != to && map_public_char(g_map.g[n]) != '.') continue;   /* roads and lanes only: no docks or bays on the way (lanes end at their dock) */
            seen[n] = 1; q[t++] = n;
        }
    }
    return 0;
}
/* v2.1: robot o's plan crosses the dead robot's cells a/b: keep the plan up to the last cell from which a way
 * around exists, and plan on from there to the same goal (the planner sees a/b parked) - the robot drives a detour
 * instead of stopping behind the dead one. 1 = re-routed. */
static int detour_replan(robot_t *o, int a, int b, int64_t kk)
{
    vr_path_t *p = &o->path;
    int goal = p->c[p->n], e = -1;
    if (goal == a || goal == b) return 0;
    for (int s2 = 0; s2 <= p->n; s2++) if (p->s[s2] > kk && (p->c[s2] == a || p->c[s2] == b)) { e = s2; break; }
    if (e <= 0) return 0;
    int j = -1;
    for (int k = e - 1; k >= 0; k--) {
        if (p->s[k] < kk + 1) break;
        if (dist_ok_without(p->c[k], goal, a, b)) { j = k; break; }
    }
    if (j < 0) return 0;
    vr_path_t save = *p;
    res_drop_path(&g_res, p, o->id, p->s[j]);
    vr_path_t np;
    if (!plan_path(&g_map, &g_res, o->id, p->c[j], p->face[j], p->s[j], goal, o->service, kk, &np, &g_ps) || j + np.n > PLAN_MAX) {
        res_take_path(&g_res, &save, o->id);   /* put the old plan back; the caller stops it short instead */
        *p = save;
        return 0;
    }
    res_take_path(&g_res, &np, o->id);
    for (int i = 1; i <= np.n; i++) { p->c[j + i] = np.c[i]; p->s[j + i] = np.s[i]; p->prof[j + i] = np.prof[i]; p->face[j + i] = np.face[i]; }
    p->prof[j] = np.prof[0]; p->n = j + np.n;
    o->dirty = 1;
    int waits = 0; for (int i = 0; i < np.n; i++) if (np.c[i] == np.c[i + 1]) waits++;
    DT.around++;
    double ws = waits * (double)TICK_NS / 1e9 * cfg.time_scale; if (ws > DT.max_wait_s) DT.max_wait_s = ws;
    tel_begin("brain", "route", vr_now_ns());
    tadd(",\"robot\":%d,\"goal\":[%.2f,%.2f],\"steps\":%d,\"waits\":%d,\"detour\":true,\"around\":%d,\"path\":[[%.2f,%.2f]", o->id, cx(&g_map, goal), cy(&g_map, goal),
         p->n - j, waits, DT.victim, cx(&g_map, p->c[j]), cy(&g_map, p->c[j]));
    for (int i = j + 1, pts = 1; i <= p->n && pts < 60; i++) if (p->c[i] != p->c[i - 1]) { tadd(",[%.2f,%.2f]", cx(&g_map, p->c[i]), cy(&g_map, p->c[i])); pts++; }
    tadd("]"); tel_end();
    trace(o->id, "replan", "brain.replan", "robot %d goes around robot %d, which stands dead on my route", o->id, DT.victim);
    return 1;
}
static void invalidate_cells(int self, int a, int b, int64_t kk)
{
    for (int i = 0; i < cfg.robots; i++) {
        robot_t *o = &r_[i];
        if (i == self || o->hold) continue;
        const vr_path_t *p = &o->path;
        int64_t enter = -1;
        for (int s = 0; s < p->n; s++) {
            if (p->s[s + 1] <= kk) continue;
            if (p->c[s] == a || p->c[s] == b || p->c[s + 1] == a || p->c[s + 1] == b) { enter = p->s[s]; break; }
        }
        if (enter < 0) continue;
        if (DT.active && DT.victim == self) {
            DT.replanned++;
            if (detour_replan(o, a, b, kk)) continue;            /* drives around */
            o->detour_for = self;                                /* stops short, then plans again (counted then) */
        }
        if (truncate_safe(o, kk, enter, kk - 1))
            trace(i, "replan", "brain.replan", "plan cut short: robot %d is held in a cell on my route", self);
        else {
            g_unavoidable++;
            logf_("WARN: robot %d cannot stop before cell held by %d (enters at tick %lld, now %lld)", i, self, (long long)enter, (long long)kk - 1);
        }
    }
}
/*@end*/

/*@region brain.hold*/
static int heading_face(float h)   /* 0 E, 1 N, 2 W, 3 S */
{
    int f = (int)lrintf(h / (float)(M_PI / 2));
    return ((f % 4) + 4) % 4;
}

static void enter_hold(robot_t *r, int kind, float x, float y, uint64_t t_ns, int64_t now_tick)
{
    int64_t k = tick_of(t_ns);
    int a, b;
    cells_at(r, k, &a, &b);
    res_drop_path(&g_res, &r->path, r->id, k + 1);
    res_park(&g_res, a, k + 1, r->id);
    if (b != a) res_park(&g_res, b, k + 1, r->id);
    /* plan stays in the struct (for reference) but the robot holds */
    r->path.n = 0; r->path.c[0] = b; r->path.s[0] = k + 1; r->path.prof[0] = PROF_WAIT;   /* nominal end cell */
    r->hold = kind; r->hold_a = a; r->hold_b = b; r->hx = x; r->hy = y; r->hold_t0 = vr_now_ns();
    if (kind == HOLD_PERSON) M.person_stops++;
    if (kind == HOLD_PERSON)
        trace(r->id, "stop_person", "brain.person_stop", "robot %d stopped: a person is %.1f m away", r->id, hypotf(x - P.x, y - P.y));
    else trace(r->id, "down", "brain.restart", "robot %d stands still; the others drive around it", r->id);
    r->ovr = 0;
    invalidate_cells(r->id, a, b, now_tick + 1);
    r->dirty = 1;
}
/*@end*/

/*@region brain.hold*/
static void leave_hold(robot_t *r, int64_t now_tick)
{
    int a = r->hold_a, b = r->hold_b;
    uint64_t now = vr_now_ns();
    float tx = cx(&g_map, b), ty = cy(&g_map, b);
    float d = hypotf(tx - r->hx, ty - r->hy);
    double need = 2.0 * sqrt(d / cfg.robot_accel) / cfg.time_scale * 1e9 + 1e8 / cfg.time_scale;   /* start-and-stop + margin */
    int64_t tb = tick_of(now) + 1;
    while ((double)(int64_t)(tick_ns(tb) - now) < need) tb++;
    if (r->busy_until && r->busy_until > r->hold_t0) r->busy_until += now - r->hold_t0;
    res_unpark(&g_res, a, r->id);
    res_unpark(&g_res, b, r->id);
    r->path.n = 1; r->path.c[0] = a; r->path.c[1] = b; r->path.s[0] = now_tick; r->path.s[1] = tb;
    r->path.prof[0] = PROF_STARTSTOP; r->path.prof[1] = PROF_WAIT;
    { int fz = heading_face(ip_[r->id].h); r->path.face[0] = r->path.face[1] = (int8_t)fz; }
    if (tb <= now_tick) r->path.s[1] = now_tick + 1;
    res_take_path(&g_res, &r->path, r->id);
    r->ovr = 1; r->ox = r->hx; r->oy = r->hy; r->ostart = now;
    if (r->hold == HOLD_PERSON) trace(r->id, "go_person", "brain.person_stop", "robot %d goes on: the person has passed", r->id);
    r->hold = HOLD_NONE;
    r->dirty = 1;
    (void)now_tick;
}
/*@end*/

/*@region brain.resync*/
/* where the plan says robot r should be at time `now` */
static void plan_pos(const robot_t *r, uint64_t now, float *x, float *y)
{
    const vr_path_t *p = &r->path;
    float x0, y0, x1, y1; uint64_t t0, t1;
    if (p->n == 0) { *x = r->ovr ? r->ox : cx(&g_map, p->c[0]); *y = r->ovr ? r->oy : cy(&g_map, p->c[0]); return; }
    for (int i = 0; i < p->n; i++) {
        step_ends(r, i, &x0, &y0, &x1, &y1, &t0, &t1);
        if (i == 0 && (int64_t)now <= (int64_t)t0) { *x = x0; *y = y0; return; }
        if ((int64_t)now < (int64_t)t1) {
            double tau = t1 > t0 ? (double)((int64_t)now - (int64_t)t0) / (double)(t1 - t0) : 1.0;   /* signed: now may be < t0 */
            float f = prof_frac(p->prof[i], tau);
            *x = x0 + (x1 - x0) * f; *y = y0 + (y1 - y0) * f;
            return;
        }
    }
    *x = cx(&g_map, p->c[p->n]); *y = cy(&g_map, p->c[p->n]);
}

/* the robot is not where its plan says (a stalled brain, starved IPC): hold it in the cells it physically
 * occupies, cut every other plan through them, and resume from where it really is */
static void enter_hold_phys(robot_t *r, float x, float y, int64_t now_tick)
{
    int a = map_cell_at(&g_map, x, y), b = a;
    float dx = x - cx(&g_map, a), dy = y - cy(&g_map, a);
    if (fabsf(dx) > 0.02f || fabsf(dy) > 0.02f) {
        int bx = a % g_map.w, by = a / g_map.w;
        if (fabsf(dx) >= fabsf(dy)) bx += dx > 0 ? 1 : -1; else by += dy > 0 ? 1 : -1;
        if (bx >= 0 && by >= 0 && bx < g_map.w && by < g_map.h) b = by * g_map.w + bx;
    }
    /* never take a cell another robot holds or owns: then back up to the centre of the cell we are in */
    if (b != a) {
        int taken = g_res.park_owner[b] >= 0 && g_res.park_owner[b] != r->id;
        for (int i = 0; i < cfg.robots && !taken; i++)
            if (i != r->id && r_[i].hold && (r_[i].hold_a == b || r_[i].hold_b == b)) taken = 1;
        if (!taken) for (int64_t t = now_tick; t < now_tick + 3 && !taken; t++) if (!res_free(&g_res, b, t, r->id)) taken = 1;
        if (taken) b = a;
    }
    res_drop_path(&g_res, &r->path, r->id, 0);
    res_park(&g_res, a, now_tick, r->id);
    if (b != a) res_park(&g_res, b, now_tick, r->id);
    r->path.n = 0; r->path.c[0] = b; r->path.s[0] = now_tick + 1; r->path.prof[0] = PROF_WAIT;
    r->hold = HOLD_LAG; r->hold_a = a; r->hold_b = b; r->hx = x; r->hy = y; r->hold_t0 = vr_now_ns(); r->ovr = 0;
    invalidate_cells(r->id, a, b, now_tick + 1);
    r->dirty = 1;
    M.resyncs++;
}
/*@end*/

static int plan_to(robot_t *r, int goal, int64_t now_tick)
{
    int start = path_end(r);
    int64_t t0 = now_tick + 1;
    if (t0 < r->path.s[r->path.n]) t0 = r->path.s[r->path.n];
    if (start == goal) return 1;
    int64_t old_from = g_res.park_from[start];
    res_unpark(&g_res, start, r->id);
    vr_path_t np;
    /*@region brain.route*/
    int face = r->path.n > 0 ? r->path.face[r->path.n] : heading_face(ip_[r->id].h);
    if (plan_path(&g_map, &g_res, r->id, start, face, t0, goal, r->service, now_tick, &np, &g_ps)) {
        res_take_path(&g_res, &np, r->id);
        int waits = 0, first_wait = -1, wait_for = -1;
        for (int i = 0; i < np.n; i++) if (np.c[i] == np.c[i + 1]) { waits++; if (first_wait < 0) first_wait = i; }
        if (first_wait >= 0) {
            int j = first_wait; while (j < np.n && np.c[j] == np.c[first_wait]) j++;
            if (j <= np.n) { size_t ix = (size_t)(np.s[first_wait] % RES_HZ) * (size_t)g_res.nc + (size_t)np.c[j];
                             if (g_res.rt[ix] == (int32_t)np.s[first_wait]) wait_for = g_res.ro[ix]; }
        }
        int detour = 0, around_id = -1;
        if (r->detour_for >= 0 && DT.active && r->detour_for == DT.victim) {   /* first plan after the dead robot cut this one */
            detour = 1; around_id = r->detour_for; r->detour_for = -1;
            int straight = dist_to(&g_map, goal)[start];
            int moves = np.n - waits;
            if (moves > straight + 1) DT.around++; else DT.waited++;
            double ws = waits * (double)TICK_NS / 1e9 * cfg.time_scale;
            if (ws > DT.max_wait_s) DT.max_wait_s = ws;
        }
        tel_begin("brain", "route", vr_now_ns());
        tadd(",\"robot\":%d,\"goal\":[%.2f,%.2f],\"steps\":%d,\"waits\":%d", r->id, cx(&g_map, goal), cy(&g_map, goal), np.n, waits);
        if (detour) tadd(",\"detour\":true,\"around\":%d", around_id);
        tadd(",\"path\":[[%.2f,%.2f]", cx(&g_map, np.c[0]), cy(&g_map, np.c[0]));
        {   /* corners only: drop waits, then keep each cell where the direction of travel changes, and the end */
            int cc[PLAN_MAX + 1], m = 0;
            for (int i = 0; i <= np.n; i++) if (m == 0 || cc[m - 1] != np.c[i]) cc[m++] = np.c[i];
            for (int i = 1, pts = 1; i < m && pts < 60; i++) {
                int last = (i == m - 1);
                int turn = !last && (cc[i + 1] - cc[i]) != (cc[i] - cc[i - 1]);
                if (last || turn) { tadd(",[%.2f,%.2f]", cx(&g_map, cc[i]), cy(&g_map, cc[i])); pts++; }
            }
        }
        tadd("]");
        tel_end();
        if (waits && wait_for >= 0) trace(r->id, "route", "brain.route", "route to (%d,%d): %d steps, waits %d ticks for robot %d", goal % g_map.w, goal / g_map.w, np.n, waits, wait_for);
        else if (waits) trace(r->id, "route", "brain.route", "route to (%d,%d): %d steps, waits %d ticks", goal % g_map.w, goal / g_map.w, np.n, waits);
        else trace(r->id, "route", "brain.route", "route to (%d,%d): %d steps, no waiting (space-time A*)", goal % g_map.w, goal / g_map.w, np.n);
        if (waits && wait_for >= 0) trace(r->id, "wait", "brain.route", "will wait %d ticks at (%d,%d): next cell reserved by robot %d", waits,
                                          np.c[first_wait] % g_map.w, np.c[first_wait] / g_map.w, wait_for);
        r->path = np;
        r->ovr = 0;
        r->fails = 0;
        r->dirty = 1;
        return 1;
    }
    res_park(&g_res, start, old_from, r->id);
    r->fails++;
    if (DT.active && getenv("VR_KILL_DEBUG")) { int va, vb; cells_at(&r_[DT.victim], now_tick, &va, &vb);
        logf_("KILLDBG plan fail r%d from (%d,%d) to (%d,%d): static way around %s; budget? ps.failed %llu", r->id, start % g_map.w, start / g_map.w, goal % g_map.w, goal / g_map.w,
              dist_ok_without(start, goal, va, vb) ? "exists" : "none", (unsigned long long)g_ps.failed); }
    if (r->fails == 1 || r->fails % 8 == 0)
        trace(r->id, "replan", "brain.route", "no free route to (%d,%d) yet (attempt %d): cells ahead reserved or parked", goal % g_map.w, goal / g_map.w, r->fails);
    { int b = r->fails < 6 ? (1 << r->fails) : 48; r->next_try = now_tick + 1 + b / 2 + (int)(frand() * (b / 2 + 1)); }
    return 0;
    /*@end*/
}

/* v2.1 (motion 0): a robot still driving to a lane cell whose place in the queue has moved deeper extends its plan
 * from the end of the current one, so it drives on into the lane without stopping at the entrance and without
 * holding the entrance against the robots behind it */
static int plan_extend(robot_t *r, int goal, int64_t now_tick)
{
    if (cfg.motion) return 0;
    int start = path_end(r);
    if (start == goal) return 1;
    int64_t t0 = r->path.s[r->path.n];
    if (t0 < now_tick + 1) return 0;
    int64_t old_from = g_res.park_from[start];
    res_unpark(&g_res, start, r->id);
    vr_path_t np;
    int face = r->path.face[r->path.n];
    if (!plan_path(&g_map, &g_res, r->id, start, face, t0, goal, r->service, now_tick, &np, &g_ps) || r->path.n + np.n > PLAN_MAX) {
        if (np.n > 0 && r->path.n + np.n > PLAN_MAX) { /* nothing reserved yet */ }
        res_park(&g_res, start, old_from, r->id);
        return 0;
    }
    res_take_path(&g_res, &np, r->id);
    int n = r->path.n;
    for (int i = 1; i <= np.n; i++) { r->path.c[n + i] = np.c[i]; r->path.s[n + i] = np.s[i]; r->path.prof[n + i] = np.prof[i]; r->path.face[n + i] = np.face[i]; }
    r->path.prof[n] = np.prof[0];
    r->path.n = n + np.n;
    r->dirty = 1;
    return 1;
}

/* ---- lanes: queue, queue, dock ---- */
static int lane_cells(int which, int *L)   /* which: 0..7 bin lane, 100 exceptions, 101 outbound, 200+c order lane; returns count, dock last */
{
    const int *q; int dock;
    if (which == 100) { q = g_map.manual.q; dock = g_map.manual.dock; }
    else if (which == 150) { q = g_map.empties.q; dock = g_map.empties.dock; }
    else if (which >= 160 && which < 162) { int k = which - 160; if (k >= g_map.nreceiving) k = 0; q = g_map.receivings[k].q; dock = g_map.receivings[k].dock; }    /* receiving docks (replenishment) */      /* v2.1 empty-order-tote stack */
    else if (which >= 101 && which < 101 + 4) { int k = which - 101; if (k >= g_map.nouts) k = 0; q = g_map.outs[k].q; dock = g_map.outs[k].dock; }
    else if (which >= 200) { q = g_map.cell[which - 200].oq; dock = g_map.cell[which - 200].odock; }
    else { q = g_map.cell[which].q; dock = g_map.cell[which].dock; }
    int n = 0;
    for (int k = 0; k < LANE_Q; k++) if (q[k] >= 0) L[n++] = q[k];
    L[n++] = dock;
    return n;
}
static int lane_cell(int c);
static int cell_taken(int c, int self)
{
    for (int i = 0; i < cfg.robots; i++) {
        if (i == self) continue;
        const robot_t *o = &r_[i];
        if (o->goal == c) return 1;
        /* a robot still driving to a lane cell it has since been told to pass (goal moved deeper) does not hold it:
         * the next robot may claim the cells behind; the reservation table keeps them apart on the way */
        if (path_end(o) == c && (o->goal < 0 || o->goal == c || !lane_cell(c))) return 1;
        if (o->hold && (o->hold_a == c || o->hold_b == c)) return 1;
    }
    return 0;
}
static int occupied_phys(int c, int self)
{
    for (int i = 0; i < cfg.robots; i++) {
        if (i == self) continue;
        const robot_t *o = &r_[i];
        if (path_end(o) == c) return 1;
        if (o->hold && (o->hold_a == c || o->hold_b == c)) return 1;
    }
    return 0;
}
/* next lane cell for robot r heading to lane `which`; -1 = wait off the road; the dock when it is there.
 * Robots already in the lane move up whenever the next cell is physically free; a robot outside
 * only targets the deepest cell it can reach through free cells (it never holds a slot it cannot reach). */
/*@region brain.lane_wait*/
static int lane_goal(robot_t *r, int which)
{
    int L[LANE_N];
    int n = lane_cells(which, L);
    int at = path_end(r), li = -1;
    for (int k = 0; k < n; k++) if (L[k] == at) li = k;
    if (li == n - 1) return L[li];
    if (li >= 0) return occupied_phys(L[li + 1], r->id) ? L[li] : L[li + 1];
    /* v2.1: at an arm's bin dock only the dock and cfg.lane_keep - 1 cells behind it may hold a waiting robot */
    int first = (which < 100 && cfg.lane_keep > 0 && n - cfg.lane_keep > 0) ? n - cfg.lane_keep : 0;
    /* a robot outside the lane takes the next place in the queue: robots already in it or heading to it fill it from
     * the dock backwards, so it targets the cell behind the last of them (they all move up as the dock frees) */
    int queued = 0;
    for (int i = 0; i < cfg.robots; i++) {
        if (i == r->id) continue;
        const robot_t *o = &r_[i]; int pe = path_end(o), in = 0;
        for (int k = 0; k < n; k++) if (L[k] == pe || L[k] == o->goal || (o->hold && (L[k] == o->hold_a || L[k] == o->hold_b))) in = 1;
        queued += in;
    }
    int idx = n - 1 - queued;
    if (idx >= first && idx >= 0 && !cell_taken(L[idx], r->id)) {
        int clear = 1;                               /* the way in up to it must not be parked on */
        for (int k = 0; k < idx; k++) if (g_res.park_owner[L[k]] >= 0 && g_res.park_owner[L[k]] != r->id) clear = 0;
        if (clear) return L[idx];
    }
    int best = -1;
    for (int k = 0; k < n; k++) { if (cell_taken(L[k], r->id)) break; if (k >= first) best = k; }
    return best >= 0 ? L[best] : -1;
}
/*@end*/

/* ---- pockets ---- */
static int nearest_pocket(robot_t *r)
{
    int at = path_end(r), best = -1, bd = 1 << 30;
    for (int i = 0; i < g_map.npockets; i++) {
        int pk = g_map.pockets[i];
        if (pocket_owner[pk] >= 0 && pocket_owner[pk] != r->id) continue;
        int d = dist_to(&g_map, pk)[at];
        if (d < bd) { bd = d; best = pk; }
    }
    return best;
}

/* the stack of empty order totes beside outbound dock k (v2.1, floors without an E station) */
static float stack_x(int k) { return cx(&g_map, g_map.outs[k].dock); }
static float stack_y(int k) { return cy(&g_map, g_map.outs[k].dock) + 0.5f; }
static void tel_load_xy(int robot, int tote, float x, float y, const char *dir)
{
    tel_begin("brain", "load", vr_now_ns());
    tadd(",\"robot\":%d,\"tote\":%d,\"x\":%.2f,\"y\":%.2f,\"dir\":\"%s\",\"ms\":%.0f,\"stack\":true", robot, tote, x, y, dir, cfg.load_s / cfg.time_scale * 1000.0);
    tel_end();
}
/* ---- telemetry helpers ---- */
static void tel_load(int robot, int tote, int cell, const char *dir)
{
    tel_begin("brain", "load", vr_now_ns());
    tadd(",\"robot\":%d,\"tote\":%d,\"x\":%.2f,\"y\":%.2f,\"dir\":\"%s\",\"ms\":%.0f", robot, tote, cx(&g_map, cell), cy(&g_map, cell), dir,
         cfg.load_s / cfg.time_scale * 1000.0);
    tel_end();
}

static void tel_order(const char *ev, const line_t *l, int robot)
{
    tel_begin("brain", "order", vr_now_ns());
    tadd(",\"ev\":\"%s\",\"order\":%d,\"line\":%d,\"sku\":%d,\"robot\":%d,\"cell\":%d", ev, l->order, l->idx, l->sku, robot, l->cell);
    tel_end();
}

static void line_finish(int li, int manual)
{
    line_t *l = &lines[li];
    l->state = manual ? 3 : 2;
    l->t_done = vr_now_ns();
    if (manual) M.lines_manual++; else M.lines_done++;
    if (M.lines_ring_n < 4096) M.lines_ring_t[M.lines_ring_n++] = l->t_done;
    else { memmove(M.lines_ring_t, M.lines_ring_t + 1, sizeof(uint64_t) * 4095); M.lines_ring_t[4095] = l->t_done; }
    tel_order(manual ? "line_exception" : "line_done", l, l->robot);
    order_t *o = &orders[l->order - 1];
    if (--o->left == 0) {
        M.orders_done++;
        tel_begin("brain", "order", vr_now_ns());
        tadd(",\"ev\":\"done\",\"order\":%d", o->id);
        tel_end();
    }
}

/* ------------------------------------------------------------------ item kinds, skills, adapt */
static char kind_of_sku[VR_SKUS][24];        /* from world/scenarios/<scenario>.json "skus" (sku -> kind name) */
static int  nkinds; static char kinds[VR_SKUS][24];
typedef struct { char name[24], prev[24]; int version; uint64_t changed; } skill_t;
static skill_t skills[VR_SKUS];              /* per kind index */
typedef struct { uint8_t exc[32], layer[32]; float sec[32]; int n, head; uint64_t last_adapt; int state; } kstat_t;  /* state 0 ok 1 failing 2 slow */
static kstat_t kstats[VR_SKUS];
static int kind_index(const char *k) { for (int i = 0; i < nkinds; i++) if (!strcmp(kinds[i], k)) return i; return -1; }
static int kind_of(int sku) { return (sku >= 0 && sku < VR_SKUS && kind_of_sku[sku][0]) ? kind_index(kind_of_sku[sku]) : -1; }

static void load_kinds(const char *path)
{
    FILE *f = fopen(path, "r");
    nkinds = 0;
    for (int i = 0; i < VR_SKUS; i++) snprintf(kind_of_sku[i], sizeof kind_of_sku[i], "sku%d", i);
    if (f) {
        char buf[8192]; size_t n = fread(buf, 1, sizeof buf - 1, f); buf[n] = 0; fclose(f);
        char *p = strstr(buf, "\"skus\"");
        if (p && (p = strchr(p, '['))) {
            for (int i = 0; i < VR_SKUS; i++) {
                char *q = strchr(p, '"'); if (!q) break;
                char *e = strchr(q + 1, '"'); if (!e) break;
                int L = (int)(e - q - 1); if (L > 23) L = 23;
                memcpy(kind_of_sku[i], q + 1, (size_t)L); kind_of_sku[i][L] = 0;
                p = e + 1;
            }
        }
    }
    for (int i = 0; i < VR_SKUS; i++) {
        if (kind_index(kind_of_sku[i]) < 0 && nkinds < VR_SKUS) snprintf(kinds[nkinds++], 24, "%s", kind_of_sku[i]);
    }
}

static void tel_skill(int k, uint64_t now, int rollback, const char *why)
{
    tel_begin("brain", "skill", now);
    tadd(",\"kind\":\"%s\",\"skus\":[", kinds[k]);
    for (int s2 = 0, f = 1; s2 < VR_SKUS; s2++) if (!strcmp(kind_of_sku[s2], kinds[k])) { tadd("%s%d", f ? "" : ",", s2); f = 0; }
    tadd("],\"name\":\"%s\",\"version\":%d", skills[k].name[0] ? skills[k].name : "builtin", skills[k].version);
    if (rollback) tadd(",\"rollback\":true,\"from\":\"%s\",\"why\":\"%s\"", skills[k].prev, why ? why : "three strikes");
    tel_end();
}

/* a finished line feeds its kind's window; raise `brain adapt` when the kind is failing or slow */
static void kind_line(int sku, int exception, int layer, double sec, uint64_t now)
{
    int k = kind_of(sku);
    if (k < 0) return;
    kstat_t *ks = &kstats[k];
    ks->exc[ks->head] = (uint8_t)exception; ks->layer[ks->head] = (uint8_t)(layer > 0 ? layer : 1); ks->sec[ks->head] = (float)sec;
    ks->head = (ks->head + 1) % 32; if (ks->n < 32) ks->n++;
    if (ks->n < 8) return;
    int ex = 0; double lay = 0, sc = 0;
    for (int i = 0; i < ks->n; i++) { ex += ks->exc[i]; lay += ks->layer[i]; sc += ks->sec[i]; }
    lay /= ks->n; sc /= ks->n;
    /* fleet-wide seconds per line, all kinds, for "slow" */
    double all = 0; int alln = 0;
    for (int j = 0; j < nkinds; j++) for (int i = 0; i < kstats[j].n; i++) { all += kstats[j].sec[i]; alln++; }
    double allm = alln ? all / alln : sc;
    const char *reason = NULL;
    if ((double)ex / ks->n > 0.10) reason = "failing";
    else if (lay > 1.6 || sc > 1.5 * allm) reason = "slow";
    int st = !reason ? 0 : !strcmp(reason, "failing") ? 1 : 2;
    if (st == ks->state) return;                       /* only when the kind's state changes */
    ks->state = st;
    if (!reason) reason = "ok";
    ks->last_adapt = now;
    tel_begin("brain", "adapt", now);
    tadd(",\"kind\":\"%s\",\"sku\":[", kinds[k]);
    for (int s2 = 0, f = 1; s2 < VR_SKUS; s2++) if (!strcmp(kind_of_sku[s2], kinds[k])) { tadd("%s%d", f ? "" : ",", s2); f = 0; }
    tadd("],\"reason\":\"%s\",\"exceptions\":%d,\"picks\":%d,\"window\":%d,\"layer_mean\":%.2f,\"s_per_line\":%.2f,\"s_per_line_all\":%.2f,\"skill\":\"%s\"",
         reason, ex, ks->n - ex, ks->n, lay, sc, allm, skills[k].name[0] ? skills[k].name : "builtin");
    tel_end();
    logf_("adapt: kind %s %s (%d exceptions / %d lines, layer mean %.2f, %.1f s/line vs %.1f)", kinds[k], reason, ex, ks->n, lay, sc, allm);
}

/* ---- visits at the arms (a tote's stay at a bin dock) and queue waits, for the last 5 minutes ---- */
#define VISIT_RING 512
static struct { uint64_t t; int arm, picks; float s; } visits[VISIT_RING]; static int nvisit;
static struct { uint64_t t; float s; } qwaits[VISIT_RING]; static int nqwait;
static void visit_end(robot_t *r, uint64_t now)
{
    if (!r->visit_t0 || r->cell < 0) return;
    int k = nvisit++ % VISIT_RING;
    visits[k].t = now; visits[k].arm = r->cell; visits[k].picks = r->visit_picks; visits[k].s = (float)((double)(now - r->visit_t0) / 1e9 * cfg.time_scale);
    tel_begin("brain", "visit", now);         /* v2.1: one line per tote visit at an arm's bin dock */
    tadd(",\"arm\":%d,\"robot\":%d,\"tote\":%d,\"picks\":%d,\"s\":%.1f", r->cell, r->id, r->tote, r->visit_picks, visits[k].s);
    tel_end();
    r->visit_t0 = 0; r->visit_picks = 0; r->visit_flag = 0;
}
static void qwait_add(float sec, uint64_t now) { int k = nqwait++ % VISIT_RING; qwaits[k].t = now; qwaits[k].s = sec; }
static int others_for_arm(int ci, int self)      /* other stock-tote robots on their way to or queued at arm ci */
{
    for (int i = 0; i < cfg.robots; i++) {
        const robot_t *o = &r_[i];
        if (i != self && o->task == TK_LINE && o->cell == ci && (o->phase == PH_TO_RACK || o->phase == PH_LOAD || o->phase == PH_TO_CELL)) return 1;
    }
    return 0;
}

/* ================================================================== cells */
static void cell_result(int ci, int ok_manual)   /* 0 ok, 1 to manual */
{
    cell_t *c = &cells[ci];
    robot_t *r = &r_[c->robot];
    if (c->line >= 0) kind_line(lines[c->line].sku, ok_manual, c->layer, (double)(vr_now_ns() - c->task_t0) / 1e9 * cfg.time_scale, vr_now_ns());
    if (r->retry) {                                   /* v2.1: outcome of a shelved tote's second try */
        tel_begin("brain", "retry", vr_now_ns());
        tadd(",\"tote\":%d,\"sku\":%d,\"kind\":\"%s\",\"robot\":%d,\"arm\":%d,\"state\":\"%s\"", r->tote, lines[c->line].sku, kind_of_sku[lines[c->line].sku], r->id, ci, ok_manual == 0 ? "picked" : "failed");
        tel_end();
        r->retry = 0;
    }
    if (ok_manual == 0) {
        c->slots++;
        lines[c->line].otote = c->order_tote;
        int sku = lines[c->line].sku, tix = lines[c->line].tote;
        if (tix >= 0 && totes[tix].stock > 0) totes[tix].stock--;       /* one item left the tote (DONE_OK) */
        line_finish(c->line, 0);
        r->phase = PH_RETURN;
        /*@region brain.batch*/
        /* batching at the dock (fixed v2.1): the tote at the arm serves at most BATCH_PER_TOTE picks per visit, and only
         * while no other robot is coming to or waiting for this arm - then it leaves, always. Lines of the same item
         * that arrive later ride the next tote (the line queue, oldest first, decides). */
        r->visit_picks++; r->visit_last = vr_now_ns();
        if (cfg.batch && !restock_draining && r->visit_picks < BATCH_PER_TOTE && (tix < 0 || totes[tix].stock != 0)) {
            int others = others_for_arm(ci, r->id);
            for (int li = line_head; li < nlines; li++) {
                line_t *l2 = &lines[li];
                if (l2->state != 0 || l2->sku != sku) continue;
                /* only lines that were already waiting when this tote reached the dock, unless nobody else needs the arm */
                if (others && l2->t_new >= r->visit_t0) break;
                l2->state = 1; l2->robot = r->id; l2->cell = ci; l2->tote = tix;
                r->line = li; r->phase = PH_PICK;
                c->committed++;                 /* balanced by the decrement below */
                M.batched++;
                tel_order("line_assigned", l2, r->id);
                trace(r->id, "batch", "brain.batch", "robot %d stays at arm %d: the same tote of %s serves order %d too", r->id, ci, kind_of_sku[sku], l2->order);
                break;
            }
        }
        /*@end*/
    } else {
        r->phase = PH_TO_MANUAL;                     /* exception: the tote goes to the exception shelf */
    }
    c->committed--;
    if (r->phase != PH_PICK) { r->goal = -1; visit_end(r, vr_now_ns()); }
    c->robot = -1; c->line = -1;
    totes_dirty = 1;
}

static void cell_pick_tel(int ci, int ok)
{
    cell_t *c = &cells[ci];
    tel_begin("cell", "pick", vr_now_ns());
    tadd(",\"cell\":%d,\"task\":%d,\"ok\":%s,\"layer\":%d,\"tool\":\"%s\",\"skill\":\"builtin\",\"item\":-1,\"fake\":true", ci, c->task,
         ok ? "true" : "false", c->layer, c->layer == 3 ? "fingers" : "suction");
    tel_end();
}

/* the outbound dock with the fewest order-tote robots heading to it or at it (several docks share the load) */
static int pick_outbound(int self)
{
    int best = 0, bl = 1 << 30;
    for (int k = 0; k < g_map.nouts; k++) {
        int load = 0;
        for (int i = 0; i < cfg.robots; i++)
            if (i != self && r_[i].task == TK_ORDER && r_[i].xlane == k && (r_[i].phase == PH_TO_X || r_[i].phase == PH_XCHG || r_[i].phase == PH_GET_EMPTY)) load++;
        if (load < bl) { bl = load; best = k; }
    }
    return best;
}

static int reset_phase;   /* (defined with the Start over code below) */
static int robot_at_dock(int ci)
{
    int dock = g_map.cell[ci].dock;
    /* (a robot counts as docked only when it is physically on the dock) */
    int64_t nt = tick_of(vr_now_ns());
    for (int i = 0; i < cfg.robots; i++) {
        robot_t *r = &r_[i];
        if (r->task == TK_LINE && r->phase == PH_PICK && r->cell == ci && path_end(r) == dock && path_done(r, nt) && !r->hold &&
            nt >= r->path.s[r->path.n] && at_cell(r, dock))
            return i;
    }
    return -1;
}

/* fake cell, mirrors the v1.5 ladder: layer 1 suction, 2 second candidate, 3 finger gripper, 4 nudge and retry;
 * all four failed -> exception (stock tote to the exception shelf). With human_assist on, a help request comes
 * between layer 4 and the exception. Every attempt fails with probability p_fail (independent; a stand-in). */
/*@region brain.exception*/
static void fake_cell_step(int ci, uint64_t now)
{
    cell_t *c = &cells[ci];
    uint64_t attempt_ns = (uint64_t)(cfg.pick_s * (0.8 + 0.4 * frand()) / cfg.time_scale * 1e9);
    if (c->state == VR_C_IDLE) {
        if (!c->order_tote || c->slots >= 6 || reset_phase) return;
        int ri = robot_at_dock(ci);
        if (ri < 0) return;
        c->robot = ri; c->line = r_[ri].line; c->task = task_seq++; c->task_t0 = now;
        c->layer = 1;
        c->t_next = now + attempt_ns;
        c->state = VR_C_BUSY;
        totes_dirty = 1;
        return;
    }
    if (c->state == VR_C_BUSY && now >= c->t_next) {
        double p_ok = c->help_answered ? cfg.p_help : 1.0 - cfg.p_fail;
        int ok = frand() < p_ok;
        cell_pick_tel(ci, ok);
        if (ok) { M.layer[c->layer - 1]++; c->state = VR_C_IDLE; c->help_answered = 0; cell_result(ci, 0); return; }
        if (c->layer < 4) { c->layer++; c->t_next = now + attempt_ns; return; }
        if (cfg.human_assist && !c->help_answered) {
            c->help_req = help_seq++; c->state = VR_C_NEED_HELP; c->help_t0 = now; c->help_answered = 0;
            c->help_answer_at = cfg.help_s > 0 ? now + (uint64_t)(cfg.help_s / cfg.time_scale * 1e9) : 0;
            M.help_open++;
            tel_begin("cell", "help", now);
            tadd(",\"cell\":%d,\"req\":%d,\"task\":%d,\"frame\":\"\",\"fake\":true", ci, c->help_req, c->task);
            tel_end();
            return;
        }
        c->state = VR_C_IDLE; c->help_answered = 0;
        cell_result(ci, 1);                          /* exception */
        return;
    }
    if (c->state == VR_C_NEED_HELP) {
        if (!c->help_answered && c->help_answer_at && now >= c->help_answer_at) { c->help_answered = 1; strcpy(c->help_by, "scripted"); }
        if (c->help_answered) {
            M.help_open--;
            tel_begin("brain", "help_answer", now); tadd(",\"req\":%d,\"by\":\"%s\"", c->help_req, c->help_by); tel_end();
            tel_begin("cell", "help", now); tadd(",\"cell\":%d,\"req\":%d,\"resolved\":\"%s\",\"fake\":true", ci, c->help_req, c->help_by); tel_end();
            c->state = VR_C_BUSY;
            c->t_next = now + attempt_ns;
            return;
        }
        if (now - c->help_t0 > (uint64_t)(cfg.help_timeout_s / cfg.time_scale * 1e9)) {
            M.help_open--;
            tel_begin("cell", "help", now); tadd(",\"cell\":%d,\"req\":%d,\"resolved\":\"timeout\",\"fake\":true", ci, c->help_req); tel_end();
            c->state = VR_C_IDLE;
            cell_result(ci, 1);
        }
    }
}
/*@end*/

/* real vr_cell processes: decide the command the IPC thread hands back */
static void real_cell_step(int ci, uint64_t now)
{
    cell_t *c = &cells[ci];
    vr_cell_status_t st;
    vr_cell_cmd_t cmd;
    int dt = 0, ds = 0, dl = 0;
    pthread_mutex_lock(&g_lock);
    st = c->st; cmd = c->cmd; int conn = c->real_connected; c->st_new = 0;
#ifdef VR_FAST
    /* a finished pick counts only once its arm time (the cell's model_ms) has passed in shift time */
    if (c->done_task) { c->f_dt = c->done_task; c->f_ds = c->done_state; c->f_dl = c->done_layer; c->done_task = 0; }
    if (c->f_dt && c->f_dt == c->task && c->f_model_task == c->task && now >= c->task_t0 + c->f_model_ns) {
        dt = c->f_dt; ds = c->f_ds; dl = c->f_dl; c->f_dt = 0;
    } else if (c->f_dt && c->f_dt != c->task) c->f_dt = 0;
#else
    if (c->done_task) { dt = c->done_task; ds = c->done_state; dl = c->done_layer; c->done_task = 0; }
#endif
    pthread_mutex_unlock(&g_lock);
    if (!conn) return;
    cmd.magic = VR_MAGIC_CMD;
    if (dt && dt != c->last_done_task && dt == c->task) {        /* a finished task, acknowledged by the IPC thread */
        c->last_done_task = dt;
        c->layer = dl > 0 ? dl : 1;
        if (ds == VR_C_DONE_OK) { if (c->layer >= 1 && c->layer <= 4) M.layer[c->layer - 1]++; cell_result(ci, 0); }
        else cell_result(ci, 1);
    }
    if (cmd.action == VR_A_PICK && st.task == cmd.task && st.state == VR_C_NEED_HELP) {
        if (c->help_req != st.help_req) { c->help_req = st.help_req; c->help_answered = 0; c->help_t0 = now; M.help_open++; }
        if (c->help_answered == 1) {
            cmd.action = VR_A_HELP_ANSWER; cmd.help_x = c->help_x; cmd.help_y = c->help_y;
            M.help_open--; c->help_answered = 2;
            tel_begin("brain", "help_answer", now); tadd(",\"req\":%d,\"by\":\"%s\"", c->help_req, c->help_by); tel_end();
        }
    } else if (cmd.action == VR_A_HELP_ANSWER) {
        if (st.state != VR_C_NEED_HELP || st.help_req != c->help_req) cmd.action = VR_A_PICK;   /* back to the task */
    } else if (cmd.action == VR_A_NONE && (st.state == VR_C_IDLE
#ifdef VR_FAST
               || ((st.state == VR_C_DONE_OK || st.state == VR_C_DONE_FAIL) && st.task == c->last_done_task)   /* a new task also acks the last DONE; the cell's wall-time lag must not shape shift time */
#endif
               ) && c->order_tote && c->slots < 6 && c->robot < 0 && !reset_phase) {   /* no new pick during a Start over */
        int ri = robot_at_dock(ci);
        if (ri >= 0) {
            c->robot = ri; c->line = r_[ri].line; c->task = task_seq++;
            cmd.action = VR_A_PICK; cmd.task = c->task; cmd.stock_tote = r_[ri].tote;
            cmd.order_tote = c->order_tote; cmd.slot = c->slots;
            c->task_t0 = now;
            { int k = kind_of(lines[c->line].sku); snprintf(cmd.skill, sizeof cmd.skill, "%s", k >= 0 ? skills[k].name : ""); }
            if (c->tool[0]) snprintf(cmd.skill, sizeof cmd.skill, "tool:%s", c->tool);   /* operator forced the tool (proposal to qnx3) */
            totes_dirty = 1;
        }
    }
    pthread_mutex_lock(&g_lock);
    if (c->cmd.action == VR_A_NONE && cmd.action == VR_A_PICK && c->cmd.task == cmd.task) cmd.action = VR_A_NONE;  /* IPC acked meanwhile */
    c->cmd = cmd;
    pthread_mutex_unlock(&g_lock);
}

/* ================================================================== dispatch + task machine */
static int free_tote_for(int sku, int at_hint, int cell_in, int *best_cost)
{
    int best = -1, bc = 1 << 30;
    const uint16_t *dl = dist_to(&g_map, cell_in);
    for (int i = 0; i < ntotes; i++) {
        tote_t *t = &totes[i];
        if (t->sku != sku || t->where != 0 || t->reserved >= 0 || t->stock == 0) continue;
        int acc = g_map.slot_acc[t->slot];
        int d = dl[acc] + (at_hint >= 0 ? dist_to(&g_map, acc)[at_hint] : 0);
        if (d < bc) { bc = d; best = i; }
    }
    *best_cost = bc;
    return best;
}

static int robot_cell_now(const robot_t *r, int64_t nt)
{
    int a, b;
    cells_at(r, nt + 1, &a, &b);
    return b;
}

static int idle_robot(const robot_t *r) { return r->alive && !r->hold && r->task == TK_IDLE && r->respawn_at == 0 && !r->parked_op; }

/* v2.1 problem shelf: one place per exception tote, the free cells of the "problem shelf" zone nearest the M dock */
#define EXC_SLOTS 128     /* problem-shelf places (Dec 14: 8 filled up, 168 of 224 to manual handling; then 24 full, 434 of 737 to manual handling on int1 -> 128, owner "more problem shelves") */
static int exc_cell[EXC_SLOTS], n_exc; static int exc_sent;
static void exc_slots_init(void)
{
    int zi = -1;
    for (int z = 0; z < g_map.nzones; z++) if (!strcmp(g_map.zones[z].name, "problem shelf")) zi = z;
    n_exc = 0;
    int used[MAP_MAXC / 8]; int nu = 0;
    for (int k = 0; k < EXC_SLOTS; k++) {
        int best = -1; float bd = 1e9f;
        for (int y = 0; y < g_map.h; y++) for (int x = 0; x < g_map.w; x++) {
            int c = y * g_map.w + x;
            if (g_map.g[c] != 'W') continue;
            if (zi >= 0 && (x < g_map.zones[zi].x0 || x > g_map.zones[zi].x1 || y < g_map.zones[zi].y0 || y > g_map.zones[zi].y1)) continue;
            int dup = 0; for (int u = 0; u < nu; u++) dup |= used[u] == c;
            if (dup) continue;
            float d = hypotf(cx(&g_map, c) - cx(&g_map, g_map.manual.dock), cy(&g_map, c) - cy(&g_map, g_map.manual.dock));
            if (d < bd) { bd = d; best = c; }
        }
        if (best < 0 || (zi < 0 && bd > 6.0f)) break;   /* a problem-shelf zone bounds the places itself; without one, within 6 cells of the M dock */
        used[nu++] = best; exc_cell[n_exc++] = best;
    }
}
static int reset_phase; static uint64_t reset_deadline, reset_hard, last_reset_ns; static char reset_by_now[16]; static int reset_auto_now = 120;   /* v2.1 Start over; auto_s: seconds parked before starting by itself (0 = never) */
static int reset_warned, waiting_start; static uint64_t wait_auto_ns;   /* Fable Dec 13: no skip; after a Start over the floor waits for {"cmd":"start"} (or 120 s) */
/* v2.1: parked robots leave their pockets one by one (one release per RELEASE_S across the floor) */
#define RELEASE_S (cfg.release_s)   /* --release-s, default 0.5 */
static uint64_t last_release_ns, started_ns;
static int release_ok(void)
{
    uint64_t now = vr_now_ns();
    if (waiting_start) return 0;                                         /* parked after a Start over: waiting for Start work */
    if (!started_ns || (double)(now - started_ns) < cfg.hold_start_s / cfg.time_scale * 1e9) return 0;   /* floor still fading in */
    if (last_release_ns && (double)(now - last_release_ns) < RELEASE_S / cfg.time_scale * 1e9) return 0;
    last_release_ns = now;
    return 1;
}
static int cell_robots(int ci)        /* stock-tote robots assigned to arm ci and not yet done there */
{
    int n = 0;
    for (int i = 0; i < cfg.robots; i++) {
        const robot_t *o = &r_[i];
        if (o->task == TK_LINE && o->cell == ci && (o->phase == PH_TO_RACK || o->phase == PH_LOAD || o->phase == PH_TO_CELL || o->phase == PH_PICK)) n++;
    }
    return n;
}

/*@region brain.assign*/
static void dispatch(int64_t nt)
{
    if (reset_phase) return;                     /* Start over: robots are going home, nothing new is assigned */
    if (repl_on && g_map.has_receiving && cfg.stock > 0 && !restock_draining) {   /* replenishment: low SKUs first, the emptiest tote of each */
        int on = 0; for (int i = 0; i < cfg.robots; i++) on += r_[i].task == TK_REPL;
        static int pick_sku[VR_SKUS];
        for (int q = 0; q < VR_SKUS; q++) { pick_sku[q] = 0; }
        for (int i = 0; i < ntotes; i++) if (totes[i].where != 4 && totes[i].where != 6 && totes[i].stock > 0) pick_sku[totes[i].sku] += totes[i].stock;
        while (on < repl_max) {
            int bt = -1;
            for (int i = 0; i < ntotes; i++) { const tote_t *t = &totes[i];
                if (t->where != 0 || t->reserved >= 0 || t->stock < 0 || t->stock >= cfg.stock || pick_sku[t->sku] >= repl_below) continue;
                if (repl_keep > 0 && t->stock > 0 && pick_sku[t->sku] - t->stock < repl_keep) continue;   /* its items are still needed on the rack */
                if (bt < 0 || pick_sku[t->sku] < pick_sku[totes[bt].sku] || (t->sku == totes[bt].sku && t->stock < totes[bt].stock)) bt = i; }
            if (bt < 0) break;
            const uint16_t *da = dist_to(&g_map, g_map.slot_acc[totes[bt].slot]);
            int best = -1, bd = 1 << 30;
            for (int i = 0; i < cfg.robots; i++) { if (!idle_robot(&r_[i])) continue; int d = da[robot_cell_now(&r_[i], nt)]; if (d < bd) { bd = d; best = i; } }
            if (best < 0) break;
            if (r_[best].pocket >= 0 && !release_ok()) break;
            robot_t *r = &r_[best];
            if (r->pocket >= 0) { pocket_owner[r->pocket] = -1; r->pocket = -1; }
            r->task = TK_REPL; r->phase = PH_TO_RACK; r->repl_ti = bt; r->line = -1; r->cell = -1; r->goal = -1; r->service = 0;
            totes[bt].reserved = best; pick_sku[totes[bt].sku] += cfg.stock;   /* counted as coming back full: one tote per SKU at a time unless still low */
            truncate_at(r, nt + 1);
            tel_begin("brain", "replenish", vr_now_ns()); tadd(",\"ev\":\"assigned\",\"tote\":%d,\"sku\":%d,\"kind\":\"%s\",\"robot\":%d,\"items\":%d", totes[bt].id, totes[bt].sku, kind_of_sku[totes[bt].sku], best, totes[bt].stock); tel_end();
            trace(best, "assigned", "brain.assign", "robot %d takes tote %d (%s, %d left) to the receiving dock for a refill", best, totes[bt].id, kind_of_sku[totes[bt].sku], totes[bt].stock);
            on++;
        }
    }
    /* every active cell keeps ORDER_ROBOTS order-tote robots: one at its O dock filling, the others bringing empties */
    for (int ci = 0; ci < cfg.ncells; ci++) {
        cell_t *c = &cells[ci];
        while (c->n_order_robots < cfg.order_robots) {
            int best = -1, bd = 1 << 30;
            for (int i = 0; i < cfg.robots; i++) {
                if (!idle_robot(&r_[i])) continue;
                int d = dist_to(&g_map, g_map.outbound.dock)[robot_cell_now(&r_[i], nt)];
                if (d < bd) { bd = d; best = i; }
            }
            if (best < 0) break;
            robot_t *r = &r_[best];
            if (r->pocket >= 0) { pocket_owner[r->pocket] = -1; r->pocket = -1; }
            /* v2.1: an order-tote robot starts empty and fetches its empty order tote from the stack E (no tote
             * appears from nowhere); floors without E fetch it at an outbound dock */
            if (!release_ok()) break;
            r->task = TK_ORDER; r->phase = PH_GET_EMPTY; r->cell = ci; r->goal = -1; r->service = 0; r->xlane = -1;
            c->n_order_robots++;
            truncate_at(r, nt + 1);
            trace(best, "assigned", "brain.assign", "robot %d fetches an empty order tote for arm %d", best, ci);
        }
    }
    /* lines, FIFO */
    int budget = restock_draining ? 0 : 16;
    for (int pass = 0; pass < 2; pass++)          /* retries of shelved totes go first, then the order queue, oldest first */
    for (int li = line_head; li < nlines && budget > 0; li++) {
        line_t *l = &lines[li];
        if (l->state != 0) { if (li == line_head && pass == 1) line_head++; continue; }
        if ((pass == 0) != (l->rtote1 != 0)) continue;
        if (cfg.batch && !l->rtote1) {
            /* robots already bringing this item serve up to BATCH_PER_TOTE waiting lines each; beyond that, send another */
            int coming = 0, cover = 0, waiting = 0;      /* cover: picks the coming totes can still give (batch limit, stock) */
            for (int i = 0; i < cfg.robots; i++) {
                robot_t *o = &r_[i];
                if (o->task == TK_LINE && o->line >= 0 && lines[o->line].sku == l->sku &&
                    (o->phase == PH_TO_RACK || o->phase == PH_LOAD || o->phase == PH_TO_CELL || o->phase == PH_PICK)) {
                    coming++;
                    int tix = lines[o->line].tote, cap = BATCH_PER_TOTE;
                    if (tix >= 0 && totes[tix].stock >= 0 && totes[tix].stock < cap) cap = totes[tix].stock;
                    cover += cap;
                }
            }
            if (coming) {
                for (int k = line_head; k < nlines && waiting <= cover; k++) if (lines[k].state == 0 && lines[k].sku == l->sku) waiting++;
                if (waiting <= cover) continue;      /* those robots' totes will serve this line too */
            }
        }
        int ci = -1, cmin = CELL_COMMIT;
        for (int k = 0; k < cfg.ncells; k++) {
            if (cells[k].n_order_robots == 0 || cells[k].paused) continue;
            if (cfg.cell_cap > 0 && cell_robots(k) >= cfg.cell_cap) continue;   /* v2.1 pull: the arm has no free place */
            if (cells[k].committed < cmin) { cmin = cells[k].committed; ci = k; }
        }
        if (l->rarm1) {                                        /* retry for a given arm: that arm, by its own queue rules */
            int ra = l->rarm1 - 1; ci = -1;
            if (cells[ra].n_order_robots > 0 && !cells[ra].paused && cells[ra].committed < CELL_COMMIT && !(cfg.cell_cap > 0 && cell_robots(ra) >= cfg.cell_cap)) ci = ra;
            if (ci < 0) continue;
        }
        if (ci < 0) break;                                     /* every cell has a full queue */
        int cost;
        int ti = l->rtote1 ? l->rtote1 - 1 : free_tote_for(l->sku, -1, g_map.cell[ci].lane_in, &cost);
        if (ti < 0) continue;                                  /* no free tote of that SKU right now */
        int acc = (l->rtote1 && (totes[ti].where == 4 || totes[ti].where == 6)) ? g_map.manual.dock : g_map.slot_acc[totes[ti].slot];
        const uint16_t *da = dist_to(&g_map, acc);
        int best = -1, bd = 1 << 30;
        for (int i = 0; i < cfg.robots; i++) {
            if (!idle_robot(&r_[i])) continue;
            int d = da[robot_cell_now(&r_[i], nt)];
            if (d < bd) { bd = d; best = i; }
        }
        if (best < 0) break;                                   /* no idle robot */
        if (r_[best].pocket >= 0 && !release_ok()) break;      /* v2.1: one robot leaves parking at a time */
        budget--;
        robot_t *r = &r_[best];
        if (r->pocket >= 0) { pocket_owner[r->pocket] = -1; r->pocket = -1; }
        r->task = TK_LINE; r->phase = PH_TO_RACK; r->line = li; r->cell = ci; r->goal = -1; r->service = 0;
        totes[ti].reserved = best;
        l->state = 1; l->robot = best; l->cell = ci; l->tote = ti;
        cells[ci].committed++;
        if (!M.t_first_line) M.t_first_line = vr_now_ns();
        truncate_at(r, nt + 1);
        tel_order("line_assigned", l, best);
        trace(best, "assigned", "brain.assign", "robot %d fetches %s for order %d: the nearest free robot, %.1f m away", best,
              kind_of_sku[l->sku], l->order, bd * VR_CELL_M);
        if (l->rtote1) {
            r->retry = 1;
            tel_begin("brain", "retry", vr_now_ns());
            tadd(",\"tote\":%d,\"sku\":%d,\"kind\":\"%s\",\"robot\":%d,\"arm\":%d,\"state\":\"sent\"", totes[ti].id, l->sku, kind_of_sku[l->sku], best, ci);
            tel_end();
        }
    }
}
/*@end*/

static int lane_cell(int c)
{
    int L[LANE_N];
    for (int w = 0; w < cfg.ncells; w++) {
        int n = lane_cells(w, L); for (int k = 0; k < n; k++) if (L[k] == c) return 1;
        n = lane_cells(200 + w, L); for (int k = 0; k < n; k++) if (L[k] == c) return 1;
    }
    for (int w = 100; w <= 100 + g_map.nouts; w++) { int n = lane_cells(w, L); for (int k = 0; k < n; k++) if (L[k] == c) return 1; }
    if (g_map.has_empties) { int n = lane_cells(150, L); for (int k = 0; k < n; k++) if (L[k] == c) return 1; }
    return 0;
}

/* a robot that has to wait goes to a parking pocket, never stands on a road (one-way roads:
 * a robot standing on one blocks everything behind it and can close a wait cycle) */
/*@region brain.lane_wait*/
static void wait_off_road(robot_t *r, int64_t nt)
{
    r->lane_wait = 1;
    if (!path_done(r, nt)) return;
    int at = path_end(r);
    if (!at_cell(r, at)) return;
    if (g_map.g[at] == 'K') return;
    if (nt < r->escape_try) return;
    r->escape_try = nt + 2;
    trace(r->id, "wait", "brain.lane_wait", "must wait: goes to a parking pocket, never waits on a one-way road");
    if (r->pocket < 0) { r->pocket = nearest_pocket(r); if (r->pocket < 0) return; pocket_owner[r->pocket] = (int16_t)r->id; }
    plan_to(r, r->pocket, nt);
}
/*@end*/

static void set_goal(robot_t *r, int goal, int end_action, int64_t nt)
{
    if (r->end_action != end_action) { r->end_action = end_action; r->dirty = 1; }
    r->goal = goal;
    if (goal < 0) return;
    if (path_end(r) == goal) return;
    if (!path_done(r, nt) && lane_cell(path_end(r)) && lane_cell(goal) && nt >= r->next_try && plan_extend(r, goal, nt)) return;
    if (!path_done(r, nt) || nt < r->next_try) return;
    int at = path_end(r);
    if (!at_cell(r, at)) return;                    /* still catching up with its last plan: plan from where it really is */
    if (g_res.park_owner[goal] >= 0 && g_res.park_owner[goal] != r->id) {     /* occupied: wait, no search */
        if (map_public_char(g_map.g[at]) == '.' && !lane_cell(at)) wait_off_road(r, nt);      /* but never on a road */
        return;
    }
    if (!plan_to(r, goal, nt) && r->fails >= 2 && map_public_char(g_map.g[at]) == '.' && !lane_cell(at)) wait_off_road(r, nt);
}

/* physically there: the robot's own reported pose is at the cell centre (it may lag its plan) */
static int at_cell(const robot_t *r, int c) { return hypotf(ip_[r->id].x - cx(&g_map, c), ip_[r->id].y - cy(&g_map, c)) < 0.03f; }
static int arrived(const robot_t *r, int goal, int64_t nt) { return goal >= 0 && path_end(r) == goal && nt >= r->path.s[r->path.n] && at_cell(r, goal); }

static void robot_step(robot_t *r, int64_t nt, uint64_t now)
{
    if (!r->alive || r->hold || r->respawn_at) return;
    if (r->pocket >= 0 && r->task != TK_IDLE && path_end(r) != r->pocket && r->goal != r->pocket) { pocket_owner[r->pocket] = -1; r->pocket = -1; }
    if (r->goal >= 0) r->lane_wait = 0;
    if (r->park_req && r->task == TK_IDLE) { r->park_req = 0; r->parked_op = 1;
        trace(r->id, "park", "brain.assign", "robot %d is parked by the operator and takes no new work", r->id); }
    tote_t *t;
    int L[LANE_N], g, nL = 0;
    switch (r->task) {
    case TK_IDLE:
        if (r->pocket < 0) { r->pocket = nearest_pocket(r); if (r->pocket >= 0) pocket_owner[r->pocket] = (int16_t)r->id; }
        if (r->pocket >= 0) set_goal(r, r->pocket, VR_R_IDLE, nt);
        break;
    case TK_LINE:
        t = &totes[lines[r->line].tote];
        switch (r->phase) {
        case PH_TO_RACK:
            if (t->where == 4 || t->where == 6) {  /* v2.1 retry: fetch the tote from the problem shelf (or back from manual handling) at the M dock */
                nL = lane_cells(100, L);
                g = lane_goal(r, 100);
                if (g < 0) { r->goal = -1; wait_off_road(r, nt); break; }
                set_goal(r, g, VR_R_WAITING, nt);
                if (arrived(r, L[nL - 1], nt)) {
                    int sc = (t->where == 4 && t->shelf >= 0 && t->shelf < n_exc) ? exc_cell[t->shelf] : L[nL - 1];   /* off its own shelf place; back from manual handling: at the M dock */
                    if (t->where == 6) { tel_begin("brain", "manual_return", now); tadd(",\"tote\":%d,\"robot\":%d,\"x\":%.2f,\"y\":%.2f", t->id, r->id, cx(&g_map, L[nL - 1]), cy(&g_map, L[nL - 1])); tel_end(); }
                    tel_load(r->id, t->id, sc, "on"); r->phase = PH_LOAD; r->busy_until = now + (uint64_t)(cfg.load_s / cfg.time_scale * 1e9);
                    set_goal(r, L[nL - 1], VR_R_LOADING, nt); r->load_cell = sc;
                    trace(r->id, "load", "brain.load", "robot %d takes tote %d (%s) off the problem shelf for another try", r->id, t->id, kind_of_sku[t->sku]);
                }
                break;
            }
            g = g_map.slot_acc[t->slot];
            set_goal(r, g, VR_R_WAITING, nt);
            if (arrived(r, g, nt)) { trace(r->id, "load", "brain.load", "robot %d lifts the tote of %s from its rack", r->id, kind_of_sku[t->sku]); tel_load(r->id, t->id, g, "on"); r->phase = PH_LOAD; r->busy_until = now + (uint64_t)(cfg.load_s / cfg.time_scale * 1e9); set_goal(r, g, VR_R_LOADING, nt); }
            break;
        case PH_LOAD:
            if (now >= r->busy_until) { int from_shelf = t->where == 4 || t->where == 6;
                                        r->busy_until = 0; t->where = 1; t->owner = r->id; r->tote = t->id; r->dirty = 1; totes_dirty = 1; r->phase = PH_TO_CELL; r->goal = -1;
                                        tel_load(r->id, t->id, from_shelf ? r->load_cell : g_map.slot_acc[t->slot], "loaded");
                                        if (from_shelf) { t->shelf = -1; } }
            break;
        case PH_TO_CELL:
            nL = lane_cells(r->cell, L);
            g = lane_goal(r, r->cell);
            if (g < 0) { r->goal = -1; if (!r->qwait_t0) r->qwait_t0 = now; if (r->end_action != VR_R_WAITING) { r->end_action = VR_R_WAITING; r->dirty = 1; } wait_off_road(r, nt); M.deadlock_waits++; break; }
            if (g != L[nL - 1] && !r->qwait_t0) r->qwait_t0 = now;          /* must queue behind the dock */
            set_goal(r, g, VR_R_WAITING, nt);
            if (arrived(r, L[nL - 1], nt)) {
                r->phase = PH_PICK; t->where = 2; totes_dirty = 1;
                qwait_add(r->qwait_t0 ? (float)((double)(now - r->qwait_t0) / 1e9 * cfg.time_scale) : 0.0f, now); r->qwait_t0 = 0;
                r->visit_t0 = now; r->visit_picks = 0; r->visit_flag = 0; r->visit_last = now;
                if (r->retry) { tel_begin("brain", "retry", now); tadd(",\"tote\":%d,\"sku\":%d,\"kind\":\"%s\",\"robot\":%d,\"arm\":%d,\"state\":\"at_arm\"", t->id, t->sku, kind_of_sku[t->sku], r->id, r->cell); tel_end(); }
            }
            break;
        case PH_PICK:
            break;                                   /* the cell moves us on (cell_result) */
        case PH_TO_MANUAL:
            nL = lane_cells(100, L);
            g = lane_goal(r, 100);
            if (g < 0) { r->goal = -1; wait_off_road(r, nt); break; }
            set_goal(r, g, VR_R_WAITING, nt);
            if (arrived(r, L[nL - 1], nt)) { tel_load(r->id, t->id, L[nL - 1], "off"); r->phase = PH_MANUAL; r->busy_until = now + (uint64_t)(cfg.load_s / cfg.time_scale * 1e9); set_goal(r, L[nL - 1], VR_R_LOADING, nt); }
            break;
        case PH_MANUAL:
            if (now >= r->busy_until) {
                /* tote parked on the exception shelf; it leaves stock; the robot is free */
                tel_load(r->id, t->id, g_map.manual.dock, "unloaded");
                { order_t *oo = &orders[lines[r->line].order - 1]; oo->exceptions++;
                  if (--oo->unshipped == 0) { tel_begin("brain", "order", now);
                      tadd(",\"ev\":\"shipped\",\"order\":%d,\"t_new\":%llu,\"t_shipped\":%llu,\"lines\":%d,\"exceptions\":%d,\"partial\":true", oo->id,
                           (unsigned long long)oo->t_new, (unsigned long long)now, oo->n, oo->exceptions); tel_end(); } }
                trace(r->id, "exception", "brain.exception", "robot %d leaves the tote of %s on the exception shelf: no grasp worked", r->id, kind_of_sku[t->sku]);
                r->busy_until = 0; line_finish(r->line, 1); t->where = 4; t->owner = -1; t->reserved = 9999; r->tote = 0; r->dirty = 1; totes_dirty = 1;
                {   /* v2.1: its own place on the problem shelf; when the shelf is full the oldest goes to manual handling */
                    int used[EXC_SLOTS] = { 0 }, oldest = -1;
                    for (int q = 0; q < ntotes; q++) if (totes[q].where == 4 && &totes[q] != t && totes[q].shelf >= 0 && totes[q].shelf < EXC_SLOTS) {
                        int pend = 0; for (int li = line_head; li < nlines; li++) if (lines[li].rtote1 == q + 1 && lines[li].state <= 1) pend = 1;
                        used[totes[q].shelf] = 1; if (!pend && (oldest < 0 || totes[q].shelved < totes[oldest].shelved)) oldest = q; }
                    int sl = -1; for (int q = 0; q < n_exc; q++) if (!used[q]) { sl = q; break; }
                    if (sl < 0 && oldest >= 0) {
                        sl = totes[oldest].shelf; totes[oldest].where = 6; totes[oldest].shelf = -1; exc_sent++;
                        trace(r->id, "exception", "brain.exception", "problem shelf full: tote %d goes to manual handling", totes[oldest].id);
                    }
                    t->shelf = sl; t->shelved = now; t->shelf_arm = r->cell;
                    { int kk = kind_of(t->sku); snprintf(t->shelf_skill, sizeof t->shelf_skill, "%s", kk >= 0 ? skills[kk].name : ""); }
                    {   line_t *ll = &lines[r->line];
                        int sc = (sl >= 0 && sl < n_exc) ? exc_cell[sl] : g_map.manual.dock;
                        tel_begin("brain", "exception", now);     /* v2.1: one event per tote shelved */
                        tadd(",\"tote\":%d,\"sku\":%d,\"kind\":\"%s\",\"arm\":%d,\"order\":%d,\"line\":%d,\"shelf_slot\":%d,\"x\":%.2f,\"y\":%.2f",
                             t->id, t->sku, kind_of_sku[t->sku], r->cell, ll->order, ll->idx, sl, cx(&g_map, sc), cy(&g_map, sc));
                        tel_end(); }
                }
                r->task = TK_IDLE; r->phase = PH_NONE; r->goal = -1; r->line = -1;
            }
            break;
        case PH_RETURN:
            if (t->where != 1) { t->where = 1; totes_dirty = 1; }
            g = g_map.slot_acc[t->slot];
            set_goal(r, g, VR_R_WAITING, nt);
            if (arrived(r, g, nt)) { trace(r->id, "unload", "brain.load", "robot %d puts the tote of %s back in its rack", r->id, kind_of_sku[t->sku]); tel_load(r->id, t->id, g, "off"); r->phase = PH_UNLOAD; r->busy_until = now + (uint64_t)(cfg.load_s / cfg.time_scale * 1e9); set_goal(r, g, VR_R_LOADING, nt); }
            break;
        case PH_UNLOAD:
            if (now >= r->busy_until) {
                tel_load(r->id, t->id, g_map.slot_acc[t->slot], "unloaded");
                r->busy_until = 0; t->where = 0; t->owner = -1; t->reserved = -1; r->tote = 0; r->dirty = 1; totes_dirty = 1;
                r->task = TK_IDLE; r->phase = PH_NONE; r->goal = -1; r->line = -1;
            }
            break;
        }
        break;
    case TK_REPL:
        t = &totes[r->repl_ti];
        switch (r->phase) {
        case PH_TO_RACK:
            g = g_map.slot_acc[t->slot];
            set_goal(r, g, VR_R_WAITING, nt);
            if (arrived(r, g, nt)) { tel_load(r->id, t->id, g, "on"); r->phase = PH_LOAD; r->busy_until = now + (uint64_t)(cfg.load_s / cfg.time_scale * 1e9); set_goal(r, g, VR_R_LOADING, nt); }
            break;
        case PH_LOAD:
            if (now >= r->busy_until) { r->busy_until = 0; t->where = 1; t->owner = r->id; r->tote = t->id; r->dirty = 1; totes_dirty = 1; r->phase = PH_TO_X; r->goal = -1;
                                        tel_load(r->id, t->id, g_map.slot_acc[t->slot], "loaded");
                                        int load[2] = { 0, 0 };              /* the receiving dock with fewer robots heading to it or at it */
                                        for (int o = 0; o < cfg.robots; o++) if (o != r->id && r_[o].task == TK_REPL && (r_[o].phase == PH_TO_X || r_[o].phase == PH_XCHG) && r_[o].xlane >= 0 && r_[o].xlane < 2) load[r_[o].xlane]++;
                                        r->xlane = (g_map.nreceiving > 1 && load[1] < load[0]) ? 1 : 0; }
            break;
        case PH_TO_X:
            nL = lane_cells(160 + (r->xlane >= 0 ? r->xlane : 0), L);
            g = lane_goal(r, 160 + (r->xlane >= 0 ? r->xlane : 0));
            if (g < 0) { r->goal = -1; wait_off_road(r, nt); break; }
            set_goal(r, g, VR_R_WAITING, nt);
            if (arrived(r, L[nL - 1], nt)) {      /* at the receiving dock: the refill starts (the world fills the tote now, the dwell is its time) */
                r->phase = PH_XCHG; r->busy_until = now + (uint64_t)(repl_dwell_s / cfg.time_scale * 1e9); set_goal(r, L[nL - 1], VR_R_LOADING, nt);
                char wm[96]; snprintf(wm, sizeof wm, "{\"cmd\":\"restock\",\"tote\":%d,\"delay\":0,\"full\":true}", t->id); world_send(wm);
                tel_begin("brain", "replenish", now); tadd(",\"ev\":\"at_dock\",\"tote\":%d,\"robot\":%d,\"items\":%d,\"x\":%.2f,\"y\":%.2f,\"dwell_s\":%.1f", t->id, r->id, t->stock, cx(&g_map, L[nL - 1]), cy(&g_map, L[nL - 1]), repl_dwell_s); tel_end();
            }
            break;
        case PH_XCHG:
            if (now >= r->busy_until) {
                int before = t->stock; t->stock = cfg.stock; r->busy_until = 0; r->phase = PH_RETURN; r->goal = -1; totes_dirty = 1;
                tel_begin("brain", "replenish", now); tadd(",\"ev\":\"refilled\",\"tote\":%d,\"robot\":%d,\"items_before\":%d,\"items\":%d", t->id, r->id, before, t->stock); tel_end();
            }
            break;
        case PH_RETURN:
            g = g_map.slot_acc[t->slot];
            set_goal(r, g, VR_R_WAITING, nt);
            if (arrived(r, g, nt)) { tel_load(r->id, t->id, g, "off"); r->phase = PH_UNLOAD; r->busy_until = now + (uint64_t)(cfg.load_s / cfg.time_scale * 1e9); set_goal(r, g, VR_R_LOADING, nt); }
            break;
        case PH_UNLOAD:
            if (now >= r->busy_until) {
                tel_load(r->id, t->id, g_map.slot_acc[t->slot], "unloaded");
                r->busy_until = 0; t->where = 0; t->owner = -1; t->reserved = -1; r->tote = 0; r->dirty = 1; totes_dirty = 1;
                tel_begin("brain", "replenish", now); tadd(",\"ev\":\"back\",\"tote\":%d,\"robot\":%d", t->id, r->id); tel_end();
                r->task = TK_IDLE; r->phase = PH_NONE; r->goal = -1; r->repl_ti = -1; r->xlane = -1;
            }
            break;
        default: r->task = TK_IDLE; r->phase = PH_NONE; r->goal = -1; break;
        }
        break;
    case TK_ORDER: {
        cell_t *c = &cells[r->cell];
        switch (r->phase) {
        case PH_GET_EMPTY: {
            int lane;
            if (g_map.has_empties) lane = 150;
            else { if (r->xlane < 0) r->xlane = pick_outbound(r->id); lane = 101 + r->xlane; }
            nL = lane_cells(lane, L);
            g = lane_goal(r, lane);
            if (g < 0 && getenv("VR_LANE_DEBUG")) {
                static uint64_t lastd; if (now - lastd > 2000000000ull) { lastd = now;
                    for (int k = 0; k < nL; k++) for (int o = 0; o < cfg.robots; o++) if (o != r->id && (path_end(&r_[o]) == L[k] || r_[o].goal == L[k] || (r_[o].hold && (r_[o].hold_a == L[k] || r_[o].hold_b == L[k]))))
                        logf_("LANE150 r%d waits: cell %d (%d,%d) held by r%d task %d ph %d end %d goal %d", r->id, k, L[k] % g_map.w, L[k] / g_map.w, o, r_[o].task, r_[o].phase, path_end(&r_[o]), r_[o].goal); } }
            if (g < 0) { r->goal = -1; wait_off_road(r, nt); break; }
            set_goal(r, g, VR_R_WAITING, nt);
            if (arrived(r, L[nL - 1], nt)) {
                /* the dwell starts: the empty tote comes off the stack onto the robot (load "on" now, "loaded" at the end) */
                r->phase = PH_EMPTY_LOAD; r->busy_until = now + (uint64_t)(cfg.load_s / cfg.time_scale * 1e9); set_goal(r, L[nL - 1], VR_R_LOADING, nt);
                r->pend_tote = next_order_tote++; r->load_cell = L[nL - 1];
                if (g_map.has_empties) tel_load(r->id, r->pend_tote, r->load_cell, "on");
                else { int k = r->xlane >= 0 ? r->xlane : 0; tel_load_xy(r->id, r->pend_tote, stack_x(k), stack_y(k), "on"); }   /* off the stack beside the dock */
            }
            break;
        }
        case PH_EMPTY_LOAD:
            if (now >= r->busy_until) {
                r->busy_until = 0; r->tote = r->pend_tote; r->pend_tote = 0; r->dirty = 1; totes_dirty = 1;
                if (g_map.has_empties) tel_load(r->id, r->tote, r->load_cell, "loaded");
                else { int k = r->xlane >= 0 ? r->xlane : 0; tel_load_xy(r->id, r->tote, stack_x(k), stack_y(k), "loaded"); }
                trace(r->id, "load", "brain.load", "empty order tote %d on board from %s, heading to cell %d's order dock", r->tote,
                      g_map.has_empties ? "the empty-tote stack" : "the empty-tote stack beside the outbound dock", r->cell);
                r->phase = PH_TO_ODOCK; r->goal = -1; r->xlane = -1;
            }
            break;
        case PH_TO_ODOCK:
            nL = lane_cells(200 + r->cell, L);
            g = lane_goal(r, 200 + r->cell);
            if (g < 0) { r->goal = -1; wait_off_road(r, nt); break; }
            set_goal(r, g, VR_R_WAITING, nt);
            if (arrived(r, L[nL - 1], nt)) {
                r->phase = PH_AT_ODOCK; c->order_robot = r->id; c->order_tote = r->tote; c->slots = 0; totes_dirty = 1;
                trace(r->id, "wait", "brain.assign", "at cell %d's order dock: order tote %d fills here (6 lines)", r->cell, r->tote);
            }
            break;
        case PH_AT_ODOCK:
            if (c->slots >= 6 && c->state == VR_C_IDLE && c->robot < 0) {
                c->order_robot = -1; c->order_tote = 0; totes_dirty = 1;
                trace(r->id, "assigned", "brain.assign", "order tote %d full: to %s, the next robot moves up", r->tote, g_map.outbound_label);
                r->phase = PH_TO_X; r->goal = -1;
            }
            break;
        case PH_TO_X:
            if (r->xlane < 0) r->xlane = pick_outbound(r->id);
            nL = lane_cells(101 + r->xlane, L);
            g = lane_goal(r, 101 + r->xlane);
            if (g < 0) { r->goal = -1; wait_off_road(r, nt); break; }
            set_goal(r, g, VR_R_WAITING, nt);
            if (arrived(r, L[nL - 1], nt)) {
                tel_load(r->id, r->tote, L[nL - 1], "off");
                if (g_map.has_empties) trace(r->id, "unload", "brain.load", "robot %d puts the full order tote on the %s belt", r->id, g_map.outbound_label);
                else trace(r->id, "unload", "brain.load", "robot %d delivers a full order tote to %s and takes an empty one", r->id, g_map.outbound_label);
                r->phase = PH_XCHG; r->busy_until = now + (uint64_t)((g_map.has_empties ? 1 : 2) * cfg.load_s / cfg.time_scale * 1e9); set_goal(r, L[nL - 1], VR_R_LOADING, nt);
            }
            break;
        case PH_XCHG:
            if (!g_map.has_empties && !r->pend_tote && r->busy_until && now + (uint64_t)(cfg.load_s / cfg.time_scale * 1e9) >= r->busy_until) {
                int k = r->xlane >= 0 ? r->xlane : 0;          /* half way: the full tote is on the belt; an empty comes off the stack beside it */
                tel_load(r->id, r->tote, g_map.outs[k].dock, "unloaded");
                r->pend_tote = next_order_tote++;
                tel_load_xy(r->id, r->pend_tote, stack_x(k), stack_y(k), "on");
            }
            if (now >= r->busy_until) {
                r->busy_until = 0;
                if (g_map.has_empties) tel_load(r->id, r->tote, g_map.outs[r->xlane >= 0 ? r->xlane : 0].dock, "unloaded");
                logf_("%s: order tote %d shipped by robot %d", g_map.outbound_label, r->tote, r->id);
                memmove(&shipped[1], &shipped[0], sizeof shipped[0] * 11); shipped[0].tote = r->tote; shipped[0].t = now;
                shipped[0].dock = g_map.outs[r->xlane >= 0 ? r->xlane : 0].dock; if (nshipped < 12) nshipped++;
                /* every order whose last line rode in this tote is now shipped */
                for (int li = 0; li < nlines; li++) {
                    if (lines[li].otote != r->tote || lines[li].state != 2) continue;
                    lines[li].otote = -1;
                    order_t *oo = &orders[lines[li].order - 1];
                    if (--oo->unshipped == 0) {
                        tel_begin("brain", "order", now);
                        tadd(",\"ev\":\"shipped\",\"order\":%d,\"tote\":%d,\"t_new\":%llu,\"t_shipped\":%llu,\"lines\":%d,\"exceptions\":%d,\"cycle_s\":%.1f",
                             oo->id, r->tote, (unsigned long long)oo->t_new, (unsigned long long)now, oo->n, oo->exceptions, (double)(now - oo->t_new) / 1e9 * cfg.time_scale);
                        tel_end();
                        trace(r->id, "shipped", "brain.load", "order %d is complete and leaves through %s", oo->id, g_map.outbound_label);
                    }
                }
                if (r->park_req) {             /* operator asked to park: hand the order duty back */
                    r->tote = 0; r->dirty = 1; totes_dirty = 1; c->n_order_robots--;
                    r->task = TK_IDLE; r->phase = PH_NONE; r->goal = -1; break;
                }
                if (g_map.has_empties) {       /* v2.1: the full tote stays on the belt; fetch the next empty at E */
                    r->tote = 0; r->dirty = 1; totes_dirty = 1;
                    r->phase = PH_GET_EMPTY; r->goal = -1; r->xlane = -1;
                } else {
                    int k = r->xlane >= 0 ? r->xlane : 0;
                    r->tote = r->pend_tote ? r->pend_tote : next_order_tote++; r->pend_tote = 0; r->dirty = 1; totes_dirty = 1;
                    tel_load_xy(r->id, r->tote, stack_x(k), stack_y(k), "loaded");
                    trace(r->id, "load", "brain.load", "robot %d takes an empty order tote from the stack beside %s dock %d", r->id, g_map.outbound_label, k);
                    r->phase = PH_TO_ODOCK; r->goal = -1; r->xlane = -1;
                }
            }
            break;
        }
        break;
    }
    }
}

/* ================================================================== processes */
/*@region brain.restart*/
#ifdef VR_FAST
/* fast simulation: the robots are stepped in this process (same control step as the robot process, vr_robot_core.c) */
static vr_robot_sim_t fsim[VR_MAX_ROBOTS]; static int falive[VR_MAX_ROBOTS];
#endif
static pid_t spawn_robot(int id, float x, float y, float h)
{
    char a_id[16], a_x[24], a_y[24], a_h[24], a_p[16], a_t[16];
    snprintf(a_id, sizeof a_id, "%d", id);
    snprintf(a_x, sizeof a_x, "%.3f", x); snprintf(a_y, sizeof a_y, "%.3f", y); snprintf(a_h, sizeof a_h, "%.3f", h);
    snprintf(a_p, sizeof a_p, "%d", cfg.robot_prio);
    snprintf(a_t, sizeof a_t, "%.0f", cfg.motion ? 1.5f * cfg.turn_dps * cfg.time_scale : 100000.0f);   /* controller headroom over the planned turn rate */
    char a_a[16], a_v[16];
    /* the plan uses the profile's acceleration and speed; the robot's controller limits have headroom (2x accel,
     * 1.1x speed) so it can track the plan and close small lags - as real robots plan inside their limits */
    snprintf(a_a, sizeof a_a, "%.3f", cfg.motion ? 2.0f * cfg.robot_accel * cfg.time_scale * cfg.time_scale : 1000.0f);
    snprintf(a_v, sizeof a_v, "%.3f", 1.1f * cfg.v_eff * cfg.time_scale);
#ifdef VR_FAST
    vr_robot_core_init(&fsim[id], id, x, y, h, (float)atof(a_t), (float)atof(a_a), (float)atof(a_v), vr_now_ns());
    falive[id] = 1;
    (void)a_id; (void)a_p;
    return 100000 + id;
#endif
    char *argv[] = {cfg.robot_bin, "--id", a_id, "--x", a_x, "--y", a_y, "--h", a_h, "--prio", a_p, "--turn-dps", a_t,
                    "--accel", a_a, "--vmax", a_v, NULL};
    pid_t pid;
    if (posix_spawn(&pid, cfg.robot_bin, NULL, NULL, argv, environ) != 0) { logf_("spawn robot %d failed: %s", id, strerror(errno)); return -1; }
    return pid;
}
/*@end*/

/* ================================================================== commands */
/* find "key" used as a key (followed by ':'), not as a value such as "cmd":"cell" */
static const char *jkey(const char *j, const char *key)
{
    char pat[48]; snprintf(pat, sizeof pat, "\"%s\"", key);
    for (const char *p = strstr(j, pat); p; p = strstr(p + 1, pat)) {
        const char *q = p + strlen(pat);
        while (*q == ' ') q++;
        if (*q == ':') { q++; while (*q == ' ') q++; return q; }
    }
    return NULL;
}
static int jnum(const char *j, const char *key, double *out)
{
    const char *p = jkey(j, key);
    if (!p) return 0;
    char *e; double v = strtod(p, &e);
    if (e == p || !isfinite(v)) return 0;
    *out = v; return 1;
}
static int jbool(const char *j, const char *key, int *out)
{
    const char *p = jkey(j, key);
    if (!p) return 0;
    if (!strncmp(p, "true", 4)) { *out = 1; return 1; }
    if (!strncmp(p, "false", 5)) { *out = 0; return 1; }
    return 0;
}
static int jstr(const char *j, const char *key, char *out, int n)
{
    const char *p = jkey(j, key);
    if (!p) return 0;
    if (*p != '"') return 0;
    p++;
    int i = 0;
    while (*p && *p != '"' && i < n - 1) out[i++] = *p++;
    out[i] = 0;
    return 1;
}

/* v2.1 stock: items of a SKU still on the floor's totes, minus lines already waiting or on their way for it */
static int sku_left(int sku)
{
    int st = 0;
    for (int i = 0; i < ntotes; i++) if (totes[i].sku == sku) { if (totes[i].stock < 0) return 1 << 20; st += totes[i].stock; }
    for (int li = line_head; li < nlines; li++) if (lines[li].sku == sku && (lines[li].state == 0 || lines[li].state == 1)) st--;
    return st;
}
static uint64_t starve_since;
static int restock_skus = 0;      /* --restock-skus N: restock when fewer than N SKUs can still be ordered (0 = off) */
static double starve_s = 120.0;
static double restock_pct = 10.0;  /* --restock-pct P: restock when pickable stock falls under P % of the start */
static double restock_finish_s = 0; /* --restock-finish S: before driving home, finish the lines in work for up to S seconds (0 = drop them, as before) */   /* --starve-s S: restock when no SKU can be ordered for S seconds */   /* when the order generator first found no SKU with stock (0: it found one) */
static int stock_total(int *start)
{
    int st = 0; *start = 0;
    for (int i = 0; i < ntotes; i++) { if (totes[i].stock < 0) { *start = 0; return 0; }
        if (totes[i].where != 4 && totes[i].where != 6) st += totes[i].stock;   /* stock on the problem shelf or in manual handling cannot be picked: it does not count */
        *start += cfg.stock; }
    return st;
}

static uint64_t g_order_carried_t;   /* set while re-creating a carried order: its original creation time */
static int reset_keep_orders;         /* this reset carries the open orders into the next epoch (restock with --carry-orders 1; Start over when asked) */
static int carry_orders = 0;          /* --carry-orders 1: a restock carries the open orders (off until proven at rate 30) */
static int new_order(const int *skus, int n)
{
    if (norders >= MAX_ORDERS || nlines + n > MAX_LINES || n <= 0) return -1;
    order_t *o = &orders[norders++];
    uint64_t tn = g_order_carried_t ? g_order_carried_t : vr_now_ns();
    o->id = norders; o->first = nlines; o->n = n; o->left = n; o->unshipped = n; o->exceptions = 0; o->t_new = tn;
    tel_begin("brain", "order", vr_now_ns());
    if (g_order_carried_t) tadd(",\"ev\":\"carried\",\"order\":%d,\"t_new\":%llu,\"lines\":[", o->id, (unsigned long long)tn);   /* an open order from before the restart */
    else tadd(",\"ev\":\"new\",\"order\":%d,\"lines\":[", o->id);
    for (int i = 0; i < n; i++) {
        line_t *l = &lines[nlines++];
        memset(l, 0, sizeof *l);
        l->order = o->id; l->idx = i; l->sku = skus[i]; l->state = 0; l->robot = -1; l->cell = -1; l->tote = -1; l->otote = -1; l->t_new = tn;
        tadd("%s%d", i ? "," : "", skus[i]);
    }
    tadd("],\"names\":[");
    for (int i = 0; i < n; i++) tadd("%s\"%s\"", i ? "," : "", kind_of_sku[skus[i]]);
    tadd("]");
    tel_end();
    return o->id;
}

static uint64_t last_order_cmd, last_kill_cmd, last_person_cmd;
static int g_argc; static char **g_argv;
static char *g_exec_args[96]; static int g_restart;     /* scenario command: restart in place with these args */
static vr_map_t g_map_try;

static int shift0[5];          /* shift totals carried from earlier epochs: lines, problem shelf, orders, restocks, kills (--shift-totals) */
static int n_kills;            /* robots killed in this epoch */
static char reset_why[48]; static double reset_starved_s;   /* shift-seconds the floor could order nothing before this reset */     /* why the last reset began (restock: which trigger) */
static int add_arg(int n, const char *a) { if (n < 94) g_exec_args[n++] = strdup(a); return n; }
static int add_argf(int n, const char *flag, const char *fmt, double v) { char b[32]; snprintf(b, sizeof b, fmt, v); n = add_arg(n, flag); return add_arg(n, b); }

/* {"cmd":"scenario","name":..,"robots":N,"seed":S,"specs":{...}}: validate the floor first (same loader and
 * validator as at start), then restart the brain in place: robots quit, the IPC name is released, execv. */
static void scenario_cmd(const char *j, uint64_t now)
{
    char name[24];
    double v;
    if (!jstr(j, "name", name, sizeof name) || !name[0]) return;
    for (char *q = name; *q; q++) if (!((*q >= 'a' && *q <= 'z') || (*q >= '0' && *q <= '9') || *q == '_')) {
        tel_begin("brain", "scenario", now); tadd(",\"ok\":false,\"name\":\"?\",\"reason\":\"name may use a-z 0-9 _ only\""); tel_end(); return; }
    int robots = cfg.robots, cells = cfg.ncells; unsigned seed = cfg.seed;
    if (jnum(j, "robots", &v)) robots = (int)v;
    if (jnum(j, "seed", &v) && v >= 0) seed = (unsigned)v;
    const char *sp = strstr(j, "\"specs\"");
    char specs[600] = "";
    if (sp) { snprintf(specs, sizeof specs, "%s", sp); }
    if (specs[0] && jnum(specs, "robots", &v)) robots = (int)v;
    if (specs[0] && jnum(specs, "cells", &v)) cells = (int)v;
    if (robots < 4) robots = 4;
    if (robots > 200) robots = 200;
    if (cells < 1) cells = 1;
    if (cells > VR_MAX_CELLS) cells = VR_MAX_CELLS;
    char dir[320], path[400], err[256];
    snprintf(dir, sizeof dir, "%s", cfg.map_path);
    char *sl = strrchr(dir, '/'); if (sl) *sl = 0; else snprintf(dir, sizeof dir, ".");
    snprintf(path, sizeof path, "%s/%s.map", dir, name);
    if (map_load(&g_map_try, path, cells, err, sizeof err) == 0 && g_map_try.npockets < robots) {
        robots = g_map_try.npockets;        /* the floor decides how many robots it can park */
    }
    if (access(path, R_OK) != 0) {
        tel_begin("brain", "scenario", now); tadd(",\"ok\":false,\"name\":\"%s\",\"reason\":\"floor file not found\"", name); tel_end();
        logf_("scenario %s: floor file %s not found", name, path);
        return;
    }
    if (map_load(&g_map_try, path, cells, err, sizeof err) || map_validate(&g_map_try, robots, err, sizeof err)) {
        for (char *q = err; *q; q++) if (*q == '"' || *q == '\\') *q = '\'';
        tel_begin("brain", "scenario", now); tadd(",\"ok\":false,\"name\":\"%s\",\"reason\":\"%s\"", name, err); tel_end();
        logf_("scenario %s rejected: %s", name, err);
        return;
    }
    int n = 0;
    n = add_arg(n, g_argv[0]);
    for (int i = 1; i < g_argc; i++) {                      /* keep the original options except what we replace */
        const char *a = g_argv[i];
        if ((!strcmp(a, "--map") || !strcmp(a, "--kinds") || !strcmp(a, "--scenario") || !strcmp(a, "--epoch") || !strcmp(a, "--reset-by") || !strcmp(a, "--reset-auto")) && i + 1 < g_argc) { i++; continue; }
        n = add_arg(n, a);
    }
    n = add_arg(n, "--scenario"); n = add_arg(n, name);
    n = add_arg(n, "--map"); n = add_arg(n, path);
    n = add_argf(n, "--robots", "%.0f", robots);
    n = add_argf(n, "--seed", "%.0f", seed);
    n = add_argf(n, "--cells", "%.0f", cells);
    if (specs[0]) {
        char g[8];
        if (jnum(specs, "robot_speed", &v)) n = add_argf(n, "--speed", "%.3f", v);
        if (jnum(specs, "robot_accel", &v)) n = add_argf(n, "--accel", "%.3f", v);
        if (jnum(specs, "arm_speed", &v)) n = add_argf(n, "--arm-speed", "%.3f", v);
        if (jnum(specs, "stop_radius", &v)) n = add_argf(n, "--stop-radius", "%.3f", v);
        if (jnum(specs, "orders_per_min", &v)) n = add_argf(n, "--rate", "%.3f", v);
        if (jnum(specs, "help_timeout", &v)) n = add_argf(n, "--help-timeout", "%.3f", v);
        if (jstr(specs, "grasp", g, sizeof g)) { n = add_arg(n, "--grasp"); n = add_arg(n, g); }
        int ha; if (jbool(specs, "human_assist", &ha)) n = add_arg(n, ha ? "--human-assist" : "--no-human-assist");
    }
    g_exec_args[n] = NULL;
    tel_begin("brain", "scenario", now); tadd(",\"ok\":true,\"name\":\"%s\",\"robots\":%d,\"seed\":%u,\"cells\":%d", name, robots, seed, cells); tel_end();
    unlink("vr_brain_skills.txt"); unlink("vr_brain_pockets.txt");     /* a new floor: no programs deployed, robots in their own pockets */
    logf_("scenario: restarting in place on %s, %d robots, seed %u, %d cells", path, robots, seed, cells);
    g_restart = 1;
}

/* ---- v2.1 "Start over": every robot drops its job and drives home to a parking pocket (30 s at most); then the
 * brain restarts in place on the same floor and seed with a new epoch: stock totes back on their slots with their
 * start stock, no order totes, order queue and counters fresh, skills kept. The world is told to reset its totes. */
static int reset_pocket[VR_MAX_ROBOTS];
static float spawn_h[VR_MAX_ROBOTS];
/* Start over: each robot gets the nearest free pocket (greedy on driving distance, shortest pairs first), so
 * nobody crosses the floor to reach "its" pocket; the restart puts each robot exactly where it parked */
static void assign_home_pockets(int64_t nt)
{
    static uint8_t taken[MAP_MAXC]; memset(taken, 0, sizeof taken);
    int done[VR_MAX_ROBOTS] = { 0 };
    for (int i = 0; i < cfg.robots; i++) reset_pocket[i] = -1;
    for (int round = 0; round < cfg.robots; round++) {
        int bi = -1, bp = -1, bd = 1 << 30;
        for (int i = 0; i < cfg.robots; i++) {
            if (done[i] || !r_[i].alive) continue;
            int at = r_[i].hold ? r_[i].hold_a : robot_cell_now(&r_[i], nt);
            for (int k = 0; k < g_map.npockets; k++) {
                int pk = g_map.pockets[k]; if (taken[pk]) continue;
                int d = dist_to(&g_map, pk)[at];
                if (d < bd) { bd = d; bi = i; bp = pk; }
            }
        }
        if (bi < 0) break;
        done[bi] = 1; reset_pocket[bi] = bp; taken[bp] = 1;
    }
    for (int k = 0; k < g_map.npockets; k++) pocket_owner[g_map.pockets[k]] = -1;
    for (int i = 0; i < cfg.robots; i++) {
        if (reset_pocket[i] < 0) reset_pocket[i] = g_map.pockets[i];
        r_[i].pocket = reset_pocket[i]; pocket_owner[reset_pocket[i]] = (int16_t)i;
    }
}
static void begin_reset(const char *by, uint64_t now)
{
    if (reset_phase) return;
    if (last_reset_ns && (double)(now - last_reset_ns) < 60e9) { logf_("reset ignored: the last one was %.0f s ago", (now - last_reset_ns) / 1e9); return; }
    last_reset_ns = now; reset_phase = 1;
    assign_home_pockets(tick_of(now));
    reset_deadline = now + (uint64_t)(30.0 / cfg.time_scale * 1e9); reset_hard = now + (uint64_t)(180.0 / cfg.time_scale * 1e9); reset_warned = 0;
    snprintf(reset_by_now, sizeof reset_by_now, "%s", by);
    if (!strcmp(by, "restock") && carry_orders) reset_keep_orders = 1;     /* a restock must not drop orders (when enabled) */
    tel_begin("brain", "reset", now); tadd(",\"epoch\":%d,\"by\":\"%s\",\"phase\":\"returning\",\"max_s\":30", cfg.epoch + 1, by);
    if (reset_why[0]) tadd(",\"why\":\"%s\",\"starved_s\":%.1f", reset_why, reset_starved_s);
    tel_end(); reset_why[0] = 0;
    {   /* the order totes on the floor leave with this restart: say so once, so a page that keeps tote state drops them */
        tel_begin("brain", "order_totes", now); tadd(",\"ev\":\"leaving\",\"totes\":["); int k = 0;
        for (int i = 0; i < cfg.robots; i++) { int t = r_[i].tote >= 5000 ? r_[i].tote : r_[i].pend_tote >= 5000 ? r_[i].pend_tote : 0; if (t) tadd("%s%d", k++ ? "," : "", t); }
        tadd("]"); tel_end(); }
    logf_("reset (%s): robots drop their jobs and drive home, then restart as epoch %d", by, cfg.epoch + 1);
}
static void world_send(const char *msg)
{
    const char *env = getenv("VERRA_WORLD_CTL");
    char host[64]; int port = 9621;
    snprintf(host, sizeof host, "%s", env && *env ? env : cfg.hub);
    char *c = strchr(host, ':');
    if (c) { *c = 0; if (env && *env) port = atoi(c + 1); }
    int fd = socket(AF_INET, SOCK_DGRAM, 0); if (fd < 0) return;
    struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, host, &a.sin_addr) == 1) sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&a, sizeof a);
    close(fd);
}
static void reset_step(uint64_t now, int64_t nt)
{
    int home = 0, alive = 0;
    for (int i = 0; i < cfg.robots; i++) {
        robot_t *r = &r_[i];
        if (!r->alive) continue;
        alive++;
        if (r->task == TK_LINE && r->phase == PH_PICK && r->cell >= 0 && cells[r->cell].robot == r->id) continue;   /* the arm finishes the pick it has started; a robot only waiting at a dock leaves at once */
        if (r->task == TK_ORDER && r->cell >= 0 && cells[r->cell].robot >= 0) continue;                                   /* its order tote is needed until that pick ends */
        if (r->task != TK_IDLE) {
            if (r->task == TK_ORDER && r->cell >= 0 && cells[r->cell].n_order_robots > 0) cells[r->cell].n_order_robots--;
            r->task = TK_IDLE; r->phase = PH_NONE; r->line = -1; r->goal = -1; r->busy_until = 0; r->xlane = -1;
            truncate_at(r, nt + 1);
        }
        r->hold = 0;                                                     /* a Start over releases operator holds */
        {   /* every robot drives to its OWN start pocket, the one it is restarted in, so nothing moves at the restart */
            int hp = reset_pocket[r->id] >= 0 ? reset_pocket[r->id] : g_map.pockets[r->id];
            if (r->pocket != hp) { if (r->pocket >= 0 && pocket_owner[r->pocket] == r->id) pocket_owner[r->pocket] = -1; r->pocket = hp; pocket_owner[hp] = (int16_t)r->id; }
        }
        if (path_end(r) == r->pocket && path_done(r, nt)) { home++; continue; }
        set_goal(r, r->pocket, VR_R_IDLE, nt);
    }
    if (home < alive) {                                                  /* no skip: wait for every robot; say so if it takes long */
        if (getenv("VR_RESET_DEBUG")) { static uint64_t lastd; if (now - lastd > 5000000000ull) { lastd = now;
            for (int i = 0; i < cfg.robots; i++) { robot_t *q = &r_[i]; if (!q->alive || (path_end(q) == q->pocket && path_done(q, nt))) continue;
                int at = robot_cell_now(q, nt);
                logf_("NOTHOME r%d at (%d,%d) end (%d,%d) pocket (%d,%d) task %d ph %d fails %d next_try %lld pathn %d hold %d dist %d", i, at % g_map.w, at / g_map.w,
                      path_end(q) % g_map.w, path_end(q) / g_map.w, q->pocket % g_map.w, q->pocket / g_map.w, q->task, q->phase, q->fails, (long long)(q->next_try - nt), q->path.n, q->hold, dist_to(&g_map, q->pocket)[at]); } } }
        if (now >= reset_deadline && !reset_warned) { reset_warned = 1; tel_begin("brain", "error", now); tadd(",\"what\":\"robots not home 30 s after Start over\",\"home\":%d,\"alive\":%d", home, alive); tel_end(); logf_("reset: %d of %d home after 30 s, still waiting", home, alive); }
        if (now < reset_hard) return;
        tel_begin("brain", "error", now); tadd(",\"what\":\"Start over forced after 180 s\",\"home\":%d,\"alive\":%d", home, alive); tel_end();
    }
    /* everyone home (or 30 s up): tell the world, restart in place with the next epoch, skills kept */
    char wm[96]; snprintf(wm, sizeof wm, "{\"cmd\":\"reset\",\"epoch\":%d}", cfg.epoch + 1); world_send(wm);
    {   FILE *pf = fopen("vr_brain_pockets.txt", "w");      /* where each robot parked: the restart spawns it right there */
        if (pf) { for (int i = 0; i < cfg.robots; i++) fprintf(pf, "%d %d %.3f %.3f %.3f\n", i, r_[i].pocket, ip_[i].x, ip_[i].y, ip_[i].h); fclose(pf); } }
    FILE *f = fopen("vr_brain_skills.txt", "w");
    if (f) { for (int k = 0; k < nkinds; k++) if (skills[k].name[0]) fprintf(f, "%s %s\n", kinds[k], skills[k].name); fclose(f); }
    remove("vr_brain_backlog.txt");
    if (reset_keep_orders) {                                 /* open orders and their unfilled lines, with their creation times */
        FILE *bf = fopen("vr_brain_backlog.txt", "w"); int nb = 0, nl = 0;
        if (bf) { for (int oi = 0; oi < norders; oi++) { order_t *o = &orders[oi]; int sk[8], m = 0;
                      for (int k = 0; k < o->n && m < 8; k++) { line_t *l = &lines[o->first + k]; if (l->state == 0 || l->state == 1) sk[m++] = l->sku; }
                      if (!m) continue;
                      fprintf(bf, "%llu %d", (unsigned long long)o->t_new, m); for (int k = 0; k < m; k++) fprintf(bf, " %d", sk[k]); fprintf(bf, "\n"); nb++; nl += m; }
                  fclose(bf); }
        tel_begin("brain", "backlog", now); tadd(",\"ev\":\"saved\",\"orders\":%d,\"lines\":%d", nb, nl); tel_end();
        logf_("reset: %d open orders (%d lines) carried into epoch %d", nb, nl, cfg.epoch + 1);
    }
    int n = 0;
    n = add_arg(n, g_argv[0]);
    for (int i = 1; i < g_argc; i++) {
        const char *a = g_argv[i];
        if ((!strcmp(a, "--epoch") || !strcmp(a, "--reset-by") || !strcmp(a, "--reset-auto") || !strcmp(a, "--vclock") || !strcmp(a, "--vend") || !strcmp(a, "--shift-totals") || !strcmp(a, "--next-order-tote")) && i + 1 < g_argc) { i++; continue; }   /* replaced, never appended twice */
        n = add_arg(n, a);
    }
    n = add_argf(n, "--epoch", "%.0f", (double)(cfg.epoch + 1));
    n = add_arg(n, "--reset-by"); n = add_arg(n, reset_by_now);
    n = add_argf(n, "--reset-auto", "%.0f", (double)reset_auto_now);
    {   char st[96]; snprintf(st, sizeof st, "%d,%d,%d,%d,%d", shift0[0] + M.lines_done, shift0[1] + M.lines_manual, shift0[2] + M.orders_done,
                              shift0[3] + (strcmp(reset_by_now, "restock") == 0), shift0[4] + n_kills);
        n = add_arg(n, "--shift-totals"); n = add_arg(n, st);
        n = add_argf(n, "--next-order-tote", "%.0f", (double)next_order_tote); }
    g_exec_args[n] = NULL;
    logf_("reset: %d of %d robots home; restarting as epoch %d", home, alive, cfg.epoch + 1);
    g_restart = 1;
}
static int watch_id[4] = {-1, -1, -1, -1}; static uint64_t watch_until[4];
static int lines_generated;

static void kill_robot(int id, int by_cmd)
{
    robot_t *r = &r_[id];
    if (!r->alive || r->pid <= 0) return;
    r->kill_ns = vr_now_ns(); r->killed_by_cmd = by_cmd; r->kill_issued = 1;
#ifdef VR_FAST
    falive[id] = 0;                                   /* the robot stops; the brain gets the same death notice as on QNX */
    pthread_mutex_lock(&g_lock);
    if (ip_[id].connected) { ip_[id].connected = 0; ip_[id].ev_gone = 1; ip_[id].gone_ns = vr_now_ns(); ip_[id].pstop = 0; ip_[id].confirm_wait = 0; }
    pthread_mutex_unlock(&g_lock);
#else
    kill(r->pid, SIGKILL);
#endif
    logf_("kill: robot %d pid %d (SIGKILL)", id, (int)r->pid);
}

/* send a shelved tote back to an arm (arm < 0: any); used by the retry command and by --auto-retry */
static void retry_tote(int tote_id, int arm, const char *by)
{
    int ti = -1; for (int q = 0; q < ntotes; q++) if (totes[q].id == tote_id) ti = q;
    if (ti < 0 || (totes[ti].where != 4 && totes[ti].where != 6)) { logf_("retry: tote %d is not on the problem shelf or in manual handling", tote_id); return; }
    for (int li = line_head; li < nlines; li++) if (lines[li].rtote1 == ti + 1 && lines[li].state <= 1) return;   /* already on its way */
    if (arm >= cfg.ncells) arm = -1;
    int sk = totes[ti].sku;
    int oi = new_order(&sk, 1);
    if (oi > 0) { lines[nlines - 1].rtote1 = ti + 1; lines[nlines - 1].rarm1 = arm >= 0 ? arm + 1 : 0;
                  logf_("retry (%s): tote %d (%s) goes back to %s as order %d", by, totes[ti].id, kind_of_sku[sk], arm >= 0 ? "its arm" : "an arm", oi); }
}
/* --auto-retry: a kind just got a different program: every tote of that kind shelved under another program goes
 * back to the arm it failed at */
static void auto_retry_kind(int k)
{
    if (!cfg.auto_retry || k < 0) return;
    for (int q = 0; q < ntotes; q++) {
        tote_t *t = &totes[q];
        if ((t->where != 4 && t->where != 6) || kind_of(t->sku) != k || !strcmp(t->shelf_skill, skills[k].name)) continue;
        retry_tote(t->id, t->shelf_arm, "auto");
    }
}

static uint64_t kill_pending_until; static char kill_pending_cmd[256];   /* a kill on the road waiting for a victim (retry_s) */
static void handle_cmd(const char *j, uint64_t now);
/* --schedule FILE: "<shift seconds> <json command>" per line, run when the shift clock passes them (fast shifts:
 * seconds from the virtual clock's start; the floor: from the brain's start) */
static struct { double t; char cmd[256]; } sched[256]; static int nsched, sched_next;
static void schedule_load(void)
{
    if (!cfg.schedule[0]) return;
    FILE *f = fopen(cfg.schedule, "r"); if (!f) { logf_("schedule %s: cannot open", cfg.schedule); return; }
    char line[320];
    while (nsched < 256 && fgets(line, sizeof line, f)) {
        char *e; double t = strtod(line, &e); if (e == line) continue;
        while (*e == ' ' || *e == '\t') e++;
        char *nl = strchr(e, '\n'); if (nl) *nl = 0;
        if (*e != '{') continue;
        sched[nsched].t = t; snprintf(sched[nsched].cmd, sizeof sched[nsched].cmd, "%s", e); nsched++;
    }
    fclose(f);
    logf_("schedule: %d commands from %s", nsched, cfg.schedule);
}
static void schedule_tick(uint64_t now, uint64_t base)
{
    while (sched_next < nsched && now >= base + (uint64_t)(sched[sched_next].t * 1e9)) {
        if (now < base + (uint64_t)(sched[sched_next].t * 1e9) + 60000000000ull) { logf_("schedule: %s", sched[sched_next].cmd); handle_cmd(sched[sched_next].cmd, now); }
        sched_next++;                                    /* an entry more than 60 s in the past (after a restart) is skipped */
    }
    if (kill_pending_until && now < kill_pending_until) { static uint64_t lastk; if (now - lastk >= 2000000000ull) { lastk = now; char c[256]; snprintf(c, sizeof c, "%s", kill_pending_cmd); handle_cmd(c, now); } }
}

static int lock_floor = 0;          /* --lock-floor 1: a recorded shift runs; floor-changing commands only from a local operator */
static int g_cmd_local = 1;         /* the command being handled came from this machine's loopback (or the brain's own schedule) */
static void handle_cmd(const char *j, uint64_t now)
{
    char cmd[24];
    double v;
    if (!jstr(j, "cmd", cmd, sizeof cmd)) return;
    if (lock_floor && (!strcmp(cmd, "scenario") || !strcmp(cmd, "rate") || !strcmp(cmd, "pause") || !strcmp(cmd, "park") || !strcmp(cmd, "hold") || !strcmp(cmd, "cell"))) {
        char by[24] = ""; jstr(j, "by", by, sizeof by);
        if (!(g_cmd_local && !strcmp(by, "operator"))) {     /* a page click must not end or change a recorded shift */
            tel_begin("brain", "error", now); tadd(",\"what\":\"a recorded shift is running: the floor is locked\",\"refused\":\"%s\",\"by\":\"%s\"", cmd, by[0] ? by : "?"); tel_end();
            logf_("lock: refused '%s' from %s (%s)", cmd, by[0] ? by : "?", g_cmd_local ? "local" : "remote");
            return;
        }
    }
    if (!strcmp(cmd, "order")) {
        if (now - last_order_cmd < 200000000ull) return;          /* <= 5 orders/s */
        const char *p = strstr(j, "\"lines\"");
        if (!p || !(p = strchr(p, '['))) return;
        int skus[32], n = 0;
        p++;
        while (*p && *p != ']' && n < 32) {
            char *e; long s = strtol(p, &e, 10);
            if (e == p) { p++; continue; }
            if (s < 0 || s >= VR_SKUS) return;                    /* whole order rejected */
            skus[n++] = (int)s; p = e;
        }
        if (n < 1 || n > 20) return;
        last_order_cmd = now;
        new_order(skus, n);
    } else if (!strcmp(cmd, "rate")) {
        if (jnum(j, "orders_per_min", &v) && v >= 0 && v <= 120) { cfg.orders_per_min = (float)v; logf_("rate: %.1f orders/min", v); }
    } else if (!strcmp(cmd, "kill")) {
        if (now - last_kill_cmd < 1000000000ull) return;
        double ds = cfg.restart_delay_ms / 1000.0; jnum(j, "down_s", &ds);
        if (ds < 0.5) ds = 0.5;
        if (ds > 60) ds = 60;
        char where[16] = ""; jstr(j, "where", where, sizeof where);
        int victim = -1, nblock = 0, blocking[VR_MAX_ROBOTS], bypass = 0; int64_t nt0 = tick_of(now);
        if (!strcmp(where, "road")) {
            /* the robot to stop: driving on a plain road cell that >= 3 other robots' plans cross in the next 15 s,
             * with a way around for each of them */
            int64_t horizon = nt0 + (int64_t)(15.0 / cfg.time_scale * 1e9 / TICK_NS);
            int best_n = 0;
            for (int i = 0; i < cfg.robots; i++) {
                robot_t *r = &r_[i];
                if (!r->alive || r->hold || r->respawn_at || r->task == TK_IDLE || path_done(r, nt0) || r->pocket >= 0) continue;
                int c = robot_cell_now(r, nt0), ca, cb; cells_at(r, nt0, &ca, &cb);
                if (map_public_char(g_map.g[c]) != '.' || lane_cell(c)) continue;
                int ids[VR_MAX_ROBOTS], n = 0, ok = 1;
                for (int k = 0; k < cfg.robots && ok; k++) {
                    if (k == i || !r_[k].alive) continue;
                    const vr_path_t *p = &r_[k].path; int hit = 0;
                    for (int st = 0; st <= p->n && !hit; st++) if (p->s[st] > nt0 && p->s[st] <= horizon && p->c[st] == c) hit = 1;
                    if (!hit) continue;
                    int kc = robot_cell_now(&r_[k], nt0);
                    if (dist_to(&g_map, c)[kc] < 4) continue;                  /* already on top of it: not a fair test of going around */
                    if (r_[k].hold || !dist_ok_without(kc, path_end(&r_[k]), ca, cb)) ok = 0;
                    ids[n++] = k;
                }
                if (!ok || n < 3 || n <= best_n) continue;
                best_n = n; victim = i; nblock = n; memcpy(blocking, ids, sizeof(int) * (size_t)n); bypass = 1;
            }
            if (victim < 0) {
                double rs = 0; jnum(j, "retry_s", &rs);
                if (rs > 0 && !kill_pending_until) { kill_pending_until = now + (uint64_t)(rs * 1e9); snprintf(kill_pending_cmd, sizeof kill_pending_cmd, "%s", j); }
                if (!kill_pending_until || now >= kill_pending_until) {
                    kill_pending_until = 0;
                    logf_("kill on road: no robot blocks 3 others with a way around right now"); tel_begin("brain", "error", now); tadd(",\"what\":\"no robot on a road with 3 others behind it and a way around\""); tel_end();
                }
                return;
            }
            kill_pending_until = 0;
        } else {
            if (!jnum(j, "robot", &v) || v < 0 || v >= cfg.robots || v != floor(v)) return;
            victim = (int)v;
        }
        last_kill_cmd = now;
        r_[victim].down_ms = (int)(ds * 1000);
        DT.victim = victim; DT.active = 1; DT.replanned = DT.around = DT.waited = 0; DT.max_wait_s = 0; DT.contacts0 = M.collisions; DT.min_sep = 1e9f; DT.t0 = now;
        for (int k = 0; k < cfg.robots; k++) r_[k].detour_for = -1;
        if (where[0]) {
            tel_begin("brain", "kill_choice", now);
            tadd(",\"robot\":%d,\"why\":\"driving on a road that %d other robots are about to cross; each has a way around\",\"blocking\":[", victim, nblock);
            for (int k = 0; k < nblock; k++) tadd("%s%d", k ? "," : "", blocking[k]);
            tadd("],\"bypass\":%s,\"down_s\":%.0f", bypass ? "true" : "false", ds);
            tel_end();
        }
        kill_robot(victim, 1);
    } else if (!strcmp(cmd, "help_answer")) {
        double req, x, y;
        char by[12] = "human";
        if (!jnum(j, "req", &req) || !jnum(j, "x", &x) || !jnum(j, "y", &y)) return;
        if (fabs(x) > 3 || fabs(y) > 3) return;
        if (!cfg.human_assist) return;                       /* fully automated unless human_assist is on (v1.5) */
        jstr(j, "by", by, sizeof by);
        if (strcmp(by, "human") && strcmp(by, "scripted")) strcpy(by, "human");
        for (int ci = 0; ci < cfg.ncells; ci++) {
            cell_t *c = &cells[ci];
            if (c->help_req == (int)req && !c->help_answered &&
                ((cfg.fake_cells && c->state == VR_C_NEED_HELP) || !cfg.fake_cells)) {
                c->help_answered = 1; c->help_x = (float)x; c->help_y = (float)y; strcpy(c->help_by, by);
            }
        }
    } else if (!strcmp(cmd, "person")) {
        int on;
        if (!jbool(j, "on", &on)) return;
        if (now - last_person_cmd < 300000000ull) return;
        last_person_cmd = now;
        double x, y;
        if (!on) { P.on = 0; logf_("person: off"); return; }
        if (!P.on) { P.on = 1; P.s = 0; P.dir = 1; }
        P.mode = 0;
        const char *pp = strstr(j, "\"path\"");
        if (pp && (pp = strchr(pp, '['))) {               /* "path":[[x,y],[x,y],...] floor metres */
            int n = 0; pp++;
            while (*pp && n < 16) {
                double ax, ay; char *e;
                while (*pp == ' ' || *pp == ',') pp++;
                if (*pp != '[') break;
                ax = strtod(pp + 1, &e); if (*e != ',') break;
                ay = strtod(e + 1, &e); if (*e != ']') break;
                if (ax < 0 || ay < 0 || ax > g_map.w * VR_CELL_M || ay > g_map.h * VR_CELL_M) break;
                P.px[n] = (float)ax; P.py[n] = (float)ay; n++;
                pp = e + 1;
            }
            if (n >= 2) {
                P.npath = n; P.mode = 2; P.s = 0; P.dir = 1; P.pause_mask = 0; P.pause_s = 3.0f; P.pause_until = 0;
                const char *pz = strstr(j, "\"pause\"");      /* "pause":[vertex,...] stop 3 s at those path points */
                if (pz && (pz = strchr(pz, '['))) { char *e; pz++; for (;;) { long v = strtol(pz, &e, 10); if (e == pz) break; if (v >= 0 && v < 16) P.pause_mask |= 1u << v; pz = e; while (*pz == ',' || *pz == ' ') pz++; } }
                double ps; if (jnum(j, "pause_s", &ps) && ps >= 0 && ps <= 30) P.pause_s = (float)ps;
                logf_("person: on, walking a %d-point path", n); return;
            }
        }
        if (jnum(j, "x", &x) && jnum(j, "y", &y) && x >= 0 && y >= 0 && x <= g_map.w * VR_CELL_M && y <= g_map.h * VR_CELL_M) {
            int best = 0; float bd = 1e9f;
            for (int i = 0; i < g_map.nwalk; i++) {
                float d = hypotf(cx(&g_map, g_map.walk[i]) - (float)x, cy(&g_map, g_map.walk[i]) - (float)y);
                if (d < bd) { bd = d; best = i; }
            }
            P.mode = 1; P.target = (float)best;
        } else if (person_auto_path()) { P.mode = 2; P.s = 0; P.dir = 1; P.pause_until = 0; return; }
        logf_("person: on mode %s", P.mode ? "goto" : "patrol");
    } else if (!strcmp(cmd, "watch")) {
        double id;
        int on = 1;
        jbool(j, "on", &on);                                   /* v1.8b: "on" missing = true */
        if (jnum(j, "robot", &id) && !on) { for (int k = 0; k < 4; k++) if (watch_id[k] == (int)id) watch_id[k] = -1; }
        else if (jnum(j, "robot", &id) && id >= 0 && id < cfg.robots && id == floor(id)) {
            int k, free_k = -1, oldest = 0;
            for (k = 0; k < 4; k++) { if (watch_id[k] == (int)id) break; if (watch_id[k] < 0 && free_k < 0) free_k = k; if (watch_until[k] < watch_until[oldest]) oldest = k; }
            if (k == 4) k = free_k >= 0 ? free_k : oldest;
            watch_id[k] = (int)id; watch_until[k] = now + 60000000000ull;
        } else if (jnum(j, "off", &id)) {
            for (int k = 0; k < 4; k++) if (watch_id[k] == (int)id) watch_id[k] = -1;
        }
    } else if (!strcmp(cmd, "hold") || !strcmp(cmd, "park")) {
        double id; int on = 1;
        if (!jnum(j, "robot", &id) || id < 0 || id >= cfg.robots || id != floor(id)) return;
        jbool(j, "on", &on);
        robot_t *r = &r_[(int)id];
        if (now - r->last_cmd_ns < 500000000ull) return;                 /* <= 2 commands/s per robot */
        r->last_cmd_ns = now;
        if (!r->alive) return;
        if (!strcmp(cmd, "hold")) {
            if (on && !r->hold) {
                enter_hold_phys(r, ip_[r->id].x, ip_[r->id].y, tick_of(now));
                r->hold = HOLD_OP; M.resyncs--;            /* not a lag re-sync */
                trace(r->id, "hold", "brain.hold", "robot %d holds still on the operator's command; the others drive around it", r->id);
            } else if (!on && r->hold == HOLD_OP) {
                r->hx = ip_[r->id].x; r->hy = ip_[r->id].y;
                leave_hold(r, tick_of(now));
                trace(r->id, "hold", "brain.hold", "robot %d released by the operator; it carries on with its job", r->id);
            }
        } else {
            if (on) {
                r->park_req = 1;
                if (r->task == TK_LINE && (r->phase == PH_TO_RACK)) {   /* no tote yet: give the line back */
                    line_t *l = &lines[r->line]; totes[l->tote].reserved = -1; l->state = 0; l->robot = -1;
                    cells[r->cell].committed--; r->task = TK_IDLE; r->phase = PH_NONE; r->goal = -1; r->line = -1;
                    truncate_at(r, tick_of(now) + 1);
                }
                trace(r->id, "park", "brain.assign", "robot %d will park when its current job allows (operator)", r->id);
            } else if (r->parked_op || r->park_req) {
                r->parked_op = 0; r->park_req = 0;
                trace(r->id, "park", "brain.assign", "robot %d is back in service (operator)", r->id);
            }
        }
    } else if (!strcmp(cmd, "cell")) {
        double id; int on; char tool[12];
        if (!jnum(j, "cell", &id) || id < 0 || id >= cfg.ncells || id != floor(id)) return;
        cell_t *c = &cells[(int)id];
        if (jbool(j, "pause", &on)) {
            c->paused = on;
            logf_("cell %d %s by the operator", (int)id, on ? "paused" : "resumed");
            tel_begin("brain", "cell_state", now); tadd(",\"cell\":%d,\"paused\":%s", (int)id, on ? "true" : "false"); tel_end();
        }
        if (jstr(j, "tool", tool, sizeof tool)) {
            if (!strcmp(tool, "suction") || !strcmp(tool, "fingers")) snprintf(c->tool, sizeof c->tool, "%s", tool);
            else if (!strcmp(tool, "auto") || !tool[0]) c->tool[0] = 0;
            tel_begin("brain", "cell_state", now); tadd(",\"cell\":%d,\"tool\":\"%s\"", (int)id, c->tool[0] ? c->tool : "auto"); tel_end();
        }
    } else if (!strcmp(cmd, "scenario")) {
        scenario_cmd(j, now);
    } else if (!strcmp(cmd, "retry")) {                          /* v2.1: a shelved exception tote goes back to an arm (operator only) */
        double tv; if (!jnum(j, "tote", &tv)) return;
        double av = -1; jnum(j, "arm", &av);
        retry_tote((int)tv, (int)av, "operator");
    } else if (!strcmp(cmd, "start")) {                          /* Start work after a Start over */
        if (waiting_start) { waiting_start = 0; tel_begin("brain", "reset", now); tadd(",\"epoch\":%d,\"phase\":\"working\"", cfg.epoch); tel_end(); logf_("start: robots released"); }
    } else if (!strcmp(cmd, "reset")) {                          /* v2.1 Start over */
        char by[16] = "operator"; jstr(j, "by", by, sizeof by);
        for (char *q = by; *q; q++) if (!((*q >= 'a' && *q <= 'z') || (*q >= '0' && *q <= '9') || *q == '_')) *q = '_';
        double au = 120; if (jnum(j, "auto_s", &au)) { if (au < 0) au = 0; if (au > 86400) au = 86400; }
        if (!reset_phase) reset_auto_now = (int)au;
        int ko = 0; if (!reset_phase && jbool(j, "keep_orders", &ko)) reset_keep_orders = ko;   /* Start over keeps the open orders only when asked */
        begin_reset(by, now);
    } else if (!strcmp(cmd, "skill")) {                          /* operator only (the hub enforces) */
        char kind[24], name[24] = "";
        if (!jstr(j, "kind", kind, sizeof kind)) return;
        jstr(j, "name", name, sizeof name);
        int k = kind_index(kind);
        if (k < 0) { logf_("skill: unknown kind '%s'", kind); return; }
        for (char *q = name; *q; q++) if (!((*q >= 'a' && *q <= 'z') || (*q >= '0' && *q <= '9') || *q == '_')) return;   /* names like shaft_v2 */
        snprintf(skills[k].prev, sizeof skills[k].prev, "%s", skills[k].name);
        snprintf(skills[k].name, sizeof skills[k].name, "%s", name);
        { char *v = strrchr(name, 'v'); skills[k].version = (v && v > name && v[-1] == '_') ? atoi(v + 1) : 0; }
        skills[k].changed = now;
        logf_("skill: kind %s -> %s (was %s)", kind, name[0] ? name : "builtin", skills[k].prev[0] ? skills[k].prev : "builtin");
        tel_skill(k, now, 0, NULL);
        auto_retry_kind(k);
    } else if (!strcmp(cmd, "skill_rollback")) {                 /* three strikes reported by a cell */
        char kind[24], why[64] = "three strikes";
        if (!jstr(j, "kind", kind, sizeof kind)) return;
        jstr(j, "why", why, sizeof why);
        for (char *q = why; *q; q++) if (*q == '"' || *q == '\\') *q = '\'';
        int k = kind_index(kind);
        if (k < 0 || !skills[k].name[0]) return;
        char cur[24]; snprintf(cur, sizeof cur, "%s", skills[k].name);
        snprintf(skills[k].name, sizeof skills[k].name, "%s", skills[k].prev);
        snprintf(skills[k].prev, sizeof skills[k].prev, "%s", cur);
        { char *v = strrchr(skills[k].name, 'v'); skills[k].version = (v && v > skills[k].name && v[-1] == '_') ? atoi(v + 1) : 0; }
        logf_("skill: kind %s rolled back %s -> %s (%s)", kind, cur, skills[k].name[0] ? skills[k].name : "builtin", why);
        tel_skill(k, now, 1, why);
    } else if (!strcmp(cmd, "pause")) {
        int on;
        if (jbool(j, "on", &on)) { static int paused; paused = on; (void)paused; cfg.orders_per_min = on ? -fabsf(cfg.orders_per_min) - 0.0001f : fabsf(cfg.orders_per_min); logf_("pause: %d", on); }
    }
}

/* ================================================================== person motion */
static void person_step(uint64_t now, float dt)
{
    if (!P.on) return;
    if (P.mode == 2) {                                   /* polyline, back and forth at 1.2 m/s */
        float total = 0, seg[16];
        for (int k = 0; k + 1 < P.npath; k++) { seg[k] = hypotf(P.px[k + 1] - P.px[k], P.py[k + 1] - P.py[k]); total += seg[k]; }
        int paused = P.pause_until && now < P.pause_until;
        if (!paused) {
            float s0 = P.s;
            P.pause_until = 0;
            P.s += P.dir * 1.2f * cfg.time_scale * dt;
            float cum = 0;
            for (int k = 0; k < P.npath; k++) {          /* crossed a pause point: stand there */
                if ((P.pause_mask >> k) & 1u) {
                    if ((P.dir > 0 && s0 < cum && P.s >= cum) || (P.dir < 0 && s0 > cum && P.s <= cum)) {
                        P.s = cum; P.pause_until = now + (uint64_t)(P.pause_s / cfg.time_scale * 1e9); paused = 1; break;
                    }
                }
                if (k + 1 < P.npath) cum += seg[k];
            }
            if (P.s >= total) { P.s = total; P.dir = -1; }
            if (P.s <= 0) { P.s = 0; P.dir = 1; }
        }
        float d = P.s, nx = P.px[0], ny = P.py[0], vx = 0, vy = 0;
        for (int k = 0; k + 1 < P.npath; k++) {
            if (d <= seg[k] || k + 2 == P.npath) {
                float f = seg[k] > 0 ? d / seg[k] : 0; if (f > 1) f = 1;
                nx = P.px[k] + (P.px[k + 1] - P.px[k]) * f; ny = P.py[k] + (P.py[k + 1] - P.py[k]) * f;
                if (seg[k] > 0 && !paused) { vx = (P.px[k + 1] - P.px[k]) / seg[k] * 1.2f * cfg.time_scale * P.dir; vy = (P.py[k + 1] - P.py[k]) / seg[k] * 1.2f * cfg.time_scale * P.dir; }
                break;
            }
            d -= seg[k];
        }
        pthread_mutex_lock(&g_lock);
        P.x = nx; P.y = ny; P.vx = vx; P.vy = vy; P.t_pub = now;
        if (vx != 0 || vy != 0) P.heading = atan2f(vy, vx) * 57.29578f;
        pthread_mutex_unlock(&g_lock);
        return;
    }
    float v = 1.2f * cfg.time_scale / VR_CELL_M;   /* walkway cells per second, 1.2 m/s */
    if (P.mode == 0) {
        P.s += P.dir * v * dt;
        if (P.s >= g_map.nwalk - 1) { P.s = (float)(g_map.nwalk - 1); P.dir = -1; }
        if (P.s <= 0) { P.s = 0; P.dir = 1; }
    } else {
        float d = P.target - P.s;
        if (fabsf(d) < v * dt) { P.s = P.target; P.dir = 0; }
        else { P.dir = d > 0 ? 1.0f : -1.0f; P.s += P.dir * v * dt; }
    }
    int i = (int)P.s; if (i >= g_map.nwalk - 1) i = g_map.nwalk - 2;
    float f = P.s - (float)i;
    float x0 = cx(&g_map, g_map.walk[i]), y0 = cy(&g_map, g_map.walk[i]);
    float x1 = cx(&g_map, g_map.walk[i + 1]), y1 = cy(&g_map, g_map.walk[i + 1]);
    float nx = x0 + (x1 - x0) * f, ny = y0 + (y1 - y0) * f;
    float speed = (P.dir == 0) ? 0 : 1.2f * cfg.time_scale;
    float len = hypotf(x1 - x0, y1 - y0);
    pthread_mutex_lock(&g_lock);
    P.x = nx; P.y = ny;
    P.vx = len > 0 ? (x1 - x0) / len * speed * P.dir : 0; P.vy = len > 0 ? (y1 - y0) / len * speed * P.dir : 0;
    if (P.vx != 0 || P.vy != 0) P.heading = atan2f(P.vy, P.vx) * 57.29578f;
    P.t_pub = now;
    pthread_mutex_unlock(&g_lock);
}

static void zone_update(int64_t nt)
{
    static int had;
    if (!P.on && !had) return;
    memset(g_res.zone, 0, sizeof g_res.zone);
    had = 0;
    if (!P.on) return;
    had = 1;
    int n = g_map.w * g_map.h;
    for (int c = 0; c < n; c++) if (hypotf(cx(&g_map, c) - P.x, cy(&g_map, c) - P.y) < R_ZONE) g_res.zone[c] = 1;
    /* plans that run into the zone within the next 6 ticks are cut short (they replan around it) */
    for (int i = 0; i < cfg.robots; i++) {
        robot_t *r = &r_[i];
        if (r->hold) continue;
        for (int s = 0; s < r->path.n; s++) {
            if (r->path.s[s + 1] <= nt + 1) continue;
            if (r->path.s[s] > nt + 6) break;
            if (g_res.zone[r->path.c[s + 1]] && !g_res.zone[r->path.c[s]]) { truncate_safe(r, nt + 1, r->path.s[s], nt); break; }
        }
    }
}

/* v2.0: the arm base stands on the line between its two adjacent dock cells, 0.50 m behind their centres:
 * bin dock = base + (-0.375, -0.50), order dock = base + (+0.375, -0.50) metres */
static float cell_base_x(int c) { return 0.5f * (cx(&g_map, g_map.cell[c].dock) + cx(&g_map, g_map.cell[c].odock)); }
static float cell_base_y(int c) { return cy(&g_map, g_map.cell[c].dock) + 0.50f; }

/* ================================================================== telemetry senders */
static void send_map(uint64_t now)
{
    /* parts: 0 = metadata only; then the arms, 4 per part ("cells":[...]); then the rows. Every part carries
     * w, h, part, parts, row0 and rows (empty where it holds no rows), all with the same "t" (contract v1.2),
     * and no part can exceed TEL_MAX bytes whatever the number of arms or docks. */
    int per = 1000 / (g_map.w + 3);
    int ncp = (cfg.ncells + 3) / 4;
    int nrp = (g_map.h + per - 1) / per;
    int parts = 1 + ncp + nrp;
    for (int p = 0; p < parts; p++) {
        int rowp = p - 1 - ncp;
        int first = rowp >= 0 ? rowp * per : 0, last = rowp >= 0 ? first + per : 0;
        if (last > g_map.h) last = g_map.h;
        tel_begin("brain", "map", now);
        tadd(",\"w\":%d,\"h\":%d,\"part\":%d,\"parts\":%d,\"row0\":%d,\"rows\":[", g_map.w, g_map.h, p, parts, first);
        for (int j = first; j < last; j++) {
            char row[MAP_MAXW + 1];
            for (int x = 0; x < g_map.w; x++) row[x] = map_public_char(g_map.g[j * g_map.w + x]);
            row[g_map.w] = 0;
            tadd("%s\"%s\"", j == first ? "" : ",", row);
        }
        tadd("]");
        if (p == 0) {
            tadd(",\"ncells\":%d,\"cell_parts\":%d", cfg.ncells, ncp);
            tadd(",\"manual\":[%.2f,%.2f],\"outbound\":[%.2f,%.2f],\"target\":\"%s\",\"robots\":%d,\"skus\":%d",
                 cx(&g_map, g_map.manual.dock), cy(&g_map, g_map.manual.dock), cx(&g_map, g_map.outbound.dock), cy(&g_map, g_map.outbound.dock),
                 cfg.target, cfg.robots, VR_SKUS);
            tadd(",\"outbounds\":[");
            for (int k = 0; k < g_map.nouts; k++) tadd("%s[%.2f,%.2f]", k ? "," : "", cx(&g_map, g_map.outs[k].dock), cy(&g_map, g_map.outs[k].dock));
            tadd("]");
            tadd(",\"outbound_label\":\"%s\",\"exceptions\":[%.2f,%.2f],\"cell_positions\":%d", g_map.outbound_label, cx(&g_map, g_map.manual.dock), cy(&g_map, g_map.manual.dock), g_map.ncellpos);
            if (g_map.has_empties) tadd(",\"empties\":[%.2f,%.2f]", cx(&g_map, g_map.empties.dock), cy(&g_map, g_map.empties.dock));   /* v2.1 */
            else { tadd(",\"empties\":["); for (int k = 0; k < g_map.nouts; k++) tadd("%s[%.2f,%.2f]", k ? "," : "", stack_x(k), stack_y(k)); tadd("]"); }
            tadd(",\"exception_slots\":[");
            for (int q = 0; q < n_exc && q < 24; q++) tadd("%s[%.2f,%.2f]", q ? "," : "", cx(&g_map, exc_cell[q]), cy(&g_map, exc_cell[q]));   /* nearest 24 only: part 0 must fit TEL_MAX */
            tadd("],\"exception_places\":%d", n_exc);
            tadd(",\"scenario\":\"%s\",\"seed\":%u,\"specs\":{\"robot_speed\":%.2f,\"robot_accel\":%.2f,\"robots\":%d,\"arm_speed\":%.2f,"
                 "\"stop_radius\":%.2f,\"stop_at_m\":%.2f,\"resume_at_m\":%.2f,\"orders_per_min\":%.1f,\"help_timeout\":%.0f,\"grasp\":\"%s\",\"human_assist\":%s,\"cells\":%d}",
                 cfg.scenario, cfg.seed, cfg.speed_mps, cfg.robot_accel, cfg.robots, cfg.arm_speed, cfg.stop_radius, R_TRIG, R_RESUME,
                 fabsf(cfg.orders_per_min), cfg.help_timeout_s, cfg.grasp, cfg.human_assist ? "true" : "false", cfg.ncells);
            tadd(",\"commands\":[\"order\",\"rate\",\"kill\",\"person\",\"help_answer\",\"pause\",\"scenario\",\"skill\",\"skill_rollback\",\"watch\",\"hold\",\"park\",\"cell\",\"reset\",\"start\"]");
            tadd(",\"fixed\":{\"robot_loop_hz\":%d,\"arm_loop_hz\":%d,\"grid_m\":%.2f}", VR_ROBOT_HZ, VR_ARM_HZ, VR_CELL_M);
        } else if (p <= ncp) {
            tadd(",\"cells\":[");
            for (int c = (p - 1) * 4; c < p * 4 && c < cfg.ncells; c++)
                tadd("%s{\"id\":%d,\"bin\":[%.3f,%.3f],\"order\":[%.3f,%.3f],\"base\":[%.3f,%.3f],\"arm_base\":[%.3f,%.3f]}", c == (p - 1) * 4 ? "" : ",", c,
                     cx(&g_map, g_map.cell[c].dock), cy(&g_map, g_map.cell[c].dock), cx(&g_map, g_map.cell[c].odock), cy(&g_map, g_map.cell[c].odock),
                     cell_base_x(c), cell_base_y(c), cell_base_x(c), cell_base_y(c) + 0.20f);   /* v2.2: the six-joint arm stands 0.20 m further back */
            tadd("]");
        }
        tel_end();
    }
    /* zones: their own datagram (with 8 cells part 0 of the map would pass 1300 B) */
    tel_begin("brain", "zones", now);
    tadd(",\"scenario\":\"%s\",\"zones\":[", cfg.scenario);
    for (int z = 0; z < g_map.nzones; z++)
        tadd("%s{\"name\":\"%s\",\"x0\":%.1f,\"y0\":%.1f,\"x1\":%.1f,\"y1\":%.1f}", z ? "," : "", g_map.zones[z].name,
             g_map.zones[z].x0 * VR_CELL_M, g_map.zones[z].y0 * VR_CELL_M, (g_map.zones[z].x1 + 1) * VR_CELL_M, (g_map.zones[z].y1 + 1) * VR_CELL_M);
    tadd("]");
    tel_end();
}

/* the process table as the brain sees it: QNX doing its job, one line every 2 s */
static void send_procs(uint64_t now, double dt_s)
{
    static int deaths; static double last_detect;
    struct sched_param sp; int pol = 0;
    pthread_getschedparam(pthread_self(), &pol, &sp);
    vr_ipc_stats_t st; vr_srv_stats(g_srv, &st);
    static uint64_t brain_rx_prev;
    double total = dt_s > 0 ? (double)(st.rx_msgs - brain_rx_prev) / dt_s : 0;
    brain_rx_prev = st.rx_msgs;
    deaths = (int)st.pulses_disc;
    if (s_kill_detect_ms.n) last_detect = s_kill_detect_ms.v[s_kill_detect_ms.n - 1];
    int alive = 0; for (int i = 0; i < cfg.robots; i++) alive += r_[i].alive;
    int ncell = 0; for (int c = 0; c < cfg.ncells; c++) ncell += cells[c].real_connected;
    tel_begin("brain", "procs", now);
    tadd(",\"target\":\"%s\",\"ipc\":\"%s\",\"totals\":{\"processes\":%d,\"msgs_per_s\":%.0f,\"deaths_detected\":%d,\"last_detect_ms\":%.2f},"
         "\"brain\":{\"name\":\"vr_brain\",\"pid\":%d,\"prio\":%d,\"policy\":\"%s\",\"ipc_prio\":%d,\"state\":\"running\",\"msgs_per_s\":%.0f},\"cells\":[",
         cfg.target, vr_ipc_api(), 1 + alive + ncell, total, deaths, last_detect, (int)getpid(), sp.sched_priority,
         pol == SCHED_FIFO ? "fifo" : pol == SCHED_RR ? "rr" : "other", cfg.ipc_prio, total);
    pthread_mutex_lock(&g_lock);
    for (int c = 0; c < cfg.ncells; c++) {
        cell_t *ce = &cells[c];
        double r = dt_s > 0 ? (double)(ce->msgs - ce->msgs_prev) / dt_s : 0; ce->msgs_prev = ce->msgs;
        tadd("%s{\"name\":\"vr_cell %d\",\"pid\":%d,\"state\":\"%s\",\"msgs_per_s\":%.1f}", c ? "," : "", c, ce->pid,
             cfg.fake_cells ? "simulated in brain" : ce->real_connected ? "running" : "absent", r);
    }
    tadd("],\"skills\":[]");
    pthread_mutex_unlock(&g_lock);
    tel_end();
    /* robots: compact rows [id, pid, prio, policy, state, msgs_per_s, last_late_us], 20 per datagram */
    for (int b = 0; b < cfg.robots; b += 20) {
        tel_begin("brain", "procs", now);
        tadd(",\"target\":\"%s\",\"part\":\"robots\",\"cols\":[\"id\",\"pid\",\"prio\",\"policy\",\"state\",\"msgs_per_s\",\"last_late_us\",\"uptime_s\",\"restarts\"],\"robots\":[", cfg.target);
        pthread_mutex_lock(&g_lock);
        for (int i = b; i < b + 20 && i < cfg.robots; i++) {
            ipcr_t *ip = &ip_[i];
            double r = dt_s > 0 ? (double)(ip->msgs - ip->msgs_prev) / dt_s : 0; ip->msgs_prev = ip->msgs;
            const char *stn = !r_[i].alive ? (r_[i].respawn_at ? "restarting" : "down") : "running";
            tadd("%s[%d,%d,%d,\"%s\",\"%s\",%.0f,%u,%.0f,%d]", i == b ? "" : ",", i, r_[i].alive ? (int)r_[i].pid : 0, cfg.robot_prio,
                 cfg.robot_prio > 0 ? "fifo" : "other", stn, r, ip->late_us,
                 r_[i].alive && r_[i].up_since ? (double)(now - r_[i].up_since) / 1e9 : 0.0, r_[i].nrestarts);
        }
        pthread_mutex_unlock(&g_lock);
        tadd("]");
        tel_end();
    }
}

static void send_watch(uint64_t now)
{
    for (int k = 0; k < 4; k++) {
        int i = watch_id[k];
        if (i < 0) continue;
        if (now > watch_until[k]) { watch_id[k] = -1; continue; }
        vr_robot_status_t st; vr_robot_cmd_t c; uint64_t msgs; uint32_t late;
        pthread_mutex_lock(&g_lock);
        st = ip_[i].last_st; c = ip_[i].last_cmd; msgs = ip_[i].msgs; late = ip_[i].late_us;
        pthread_mutex_unlock(&g_lock);
        tel_begin("brain", "watch", now);
        tadd(",\"robot\":%d,\"api\":\"%s\",\"status\":{\"magic\":%u,\"id\":%d,\"seq\":%u,\"x\":%.3f,\"y\":%.3f,\"heading\":%.3f,\"state\":%d,\"tote\":%d,"
             "\"t_ns\":%llu,\"late_us\":%u},\"cmd\":{\"magic\":%u,\"action\":%d,\"fx\":%.3f,\"fy\":%.3f,\"tx\":%.3f,\"ty\":%.3f,"
             "\"seg_start_ns\":%llu,\"seg_dur_ns\":%llu,\"tote\":%d,\"quit\":%d},\"late_us\":%u,\"msgs\":%llu",
             i, vr_ipc_api(), st.magic, st.id, st.seq, st.x, st.y, st.heading, st.state, st.tote, (unsigned long long)st.t_ns, st.late_us,
             c.magic, c.action, c.fx, c.fy, c.tx, c.ty, (unsigned long long)c.seg_start_ns, (unsigned long long)c.seg_dur_ns, c.tote, c.quit,
             late, (unsigned long long)msgs);
        tel_end();
    }
}

static void send_robots(uint64_t now)
{
    /* which robots drive backwards (out of a dead end, heading kept): movement since the last send against heading */
    static float lx[VR_MAX_ROBOTS], ly[VR_MAX_ROBOTS]; static uint8_t rev[VR_MAX_ROBOTS];
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < cfg.robots; i++) {
        float dx = ip_[i].x - lx[i], dy = ip_[i].y - ly[i], d = hypotf(dx, dy);
        if (d > 0.02f && d < 1.0f) rev[i] = (dx * cosf(ip_[i].h) + dy * sinf(ip_[i].h)) < -0.5f * d;
        else if (d <= 0.005f) rev[i] = 0;
        lx[i] = ip_[i].x; ly[i] = ip_[i].y;
    }
    pthread_mutex_unlock(&g_lock);
    for (int b = 0; b < cfg.robots; b += 20) {
        tel_begin("brain", "robots", now);
        tadd(",\"r\":[");
        pthread_mutex_lock(&g_lock);
        for (int i = b; i < b + 20 && i < cfg.robots; i++) {
            int st = r_[i].alive ? ip_[i].cur_action : VR_R_DOWN;
            if (!r_[i].alive) st = VR_R_DOWN;
            /* 7th element: why it is not moving ("" when moving / loading): person | separation | lease | lane | route | down */
            const char *why = "";
            if (!r_[i].alive) why = "down";
            else if (ip_[i].pstop || r_[i].hold == HOLD_PERSON) why = "person";
            else if (r_[i].hold == HOLD_OP || r_[i].parked_op) why = "operator";
            else if (ip_[i].sep_hold) why = "separation";
            else if (ip_[i].lease_flag) why = "lease";
            else if (st == VR_R_WAITING) why = r_[i].lane_wait ? "lane" : "route";
            tadd("%s[%d,%.3f,%.3f,%.3f,%d,%d,\"%s\"]", i == b ? "" : ",", i, ip_[i].x, ip_[i].y, ip_[i].h, st, r_[i].tote, why);
        }
        pthread_mutex_unlock(&g_lock);
        tadd("],\"rev\":[");                 /* v2.1: ids in this part driving backwards */
        for (int i = b, n = 0; i < b + 20 && i < cfg.robots; i++) if (rev[i]) tadd("%s%d", n++ ? "," : "", i);
        tadd("]");
        tel_end();
    }
}

/* one entry per tote: [tote,x,y,where,sku]; where 0 rack 1 on robot (x = robot id) 2 bin dock 3 order dock 4 exceptions 5 outbound */
static int tote_entry(int i, char *out, int n, int *sig)
{
    tote_t *t = &totes[i];
    int where = t->where;
    *sig = where * 100000 + (t->owner + 1) + (t->stock + 1) * 1000000;
    if (where == 0) return snprintf(out, (size_t)n, "[%d,%.2f,%.2f,0,%d,%d]", t->id, cx(&g_map, g_map.slots[t->slot]), cy(&g_map, g_map.slots[t->slot]), t->sku, t->stock);
    if (where == 1) return snprintf(out, (size_t)n, "[%d,%d,0,1,%d,%d]", t->id, t->owner >= 0 ? t->owner : 0, t->sku, t->stock);
    if (where == 2) {
        int c = r_[t->owner >= 0 ? t->owner : 0].cell; if (c < 0) c = 0;
        return snprintf(out, (size_t)n, "[%d,%.2f,%.2f,2,%d,%d]", t->id, cx(&g_map, g_map.cell[c].dock), cy(&g_map, g_map.cell[c].dock), t->sku, t->stock);
    }
    if (where == 4) { int c = (t->shelf >= 0 && t->shelf < n_exc) ? exc_cell[t->shelf] : g_map.manual.dock;
        return snprintf(out, (size_t)n, "[%d,%.2f,%.2f,4,%d,%d]", t->id, cx(&g_map, c), cy(&g_map, c), t->sku, t->stock); }
    return 0;
}

static int tote_sig_sent[MAX_TOTES];
static void send_totes(uint64_t now, int full)
{
    static char items[MAX_TOTES + 64][48];
    int n = 0, sig;
    for (int i = 0; i < ntotes; i++) {
        char e[48];
        if (!tote_entry(i, e, sizeof e, &sig)) continue;
        if (!full && sig == tote_sig_sent[i]) continue;
        tote_sig_sent[i] = sig;
        memcpy(items[n++], e, sizeof e);
    }
    /* order totes (few): always included */
    for (int i = 0; i < cfg.robots; i++) {
        if (r_[i].task != TK_ORDER || !r_[i].tote) continue;
        int c = r_[i].cell;
        if (r_[i].phase == PH_AT_ODOCK) snprintf(items[n++], 48, "[%d,%.2f,%.2f,3,-1]", r_[i].tote, cx(&g_map, g_map.cell[c].odock), cy(&g_map, g_map.cell[c].odock));
        else snprintf(items[n++], 48, "[%d,%d,0,1,-1]", r_[i].tote, i);
    }
    for (int k = 0; k < nshipped; k++)       /* order totes delivered to shipping, listed for 30 s */
        if (now - shipped[k].t < (uint64_t)(30e9 / cfg.time_scale))
            snprintf(items[n++], 48, "[%d,%.2f,%.2f,5,-1]", shipped[k].tote, cx(&g_map, shipped[k].dock), cy(&g_map, shipped[k].dock));
    int per = 44, parts = (n + per - 1) / per;   /* ~27 B per entry: <= 1250 B per datagram */
    for (int p = 0; p < parts; p++) {
        tel_begin("brain", "totes", now);
        tadd(",\"full\":%s,\"part\":%d,\"parts\":%d,\"totes\":[", full ? "true" : "false", p, parts);
        for (int i = p * per; i < (p + 1) * per && i < n; i++) tadd("%s%s", i == p * per ? "" : ",", items[i]);
        tadd("]");
        tel_end();
    }
    totes_dirty = 0;
}

static double lines_per_hour_window(uint64_t now, double window_real_s)
{
    int n = 0;
    for (int i = M.lines_ring_n - 1; i >= 0; i--) { if ((double)(now - M.lines_ring_t[i]) / 1e9 > window_real_s) break; n++; }
    double span = window_real_s;
    if (M.t_first_line && (double)(now - M.t_first_line) / 1e9 < span) span = (double)(now - M.t_first_line) / 1e9;
    if (span < 1) return 0;
    return n / (span * cfg.time_scale) * 3600.0;
}

static void send_metric(uint64_t now)
{
    int alive = 0;
    for (int i = 0; i < cfg.robots; i++) alive += r_[i].alive;
    double total_h = M.t_first_line ? (double)(now - M.t_first_line) / 1e9 * cfg.time_scale / 3600.0 : 0;
    tel_begin("brain", "metric", now);
    tadd(",\"lines_done\":%d,\"lines_manual\":%d,\"lines_per_hour\":%.0f,\"lines_per_hour_total\":%.0f,\"orders_done\":%d,\"robots_alive\":%d,"
         "\"restarts\":%d,\"collisions\":%d,\"help_open\":%d,\"layer\":[%d,%d,%d,%d],\"sim_speed\":%.2f,\"min_sep_m\":%.3f,"
         "\"sep_stops\":%d,\"lease_holds\":%d,\"resyncs\":%d,\"batched\":%d,\"robot_speed\":%.2f,\"arm_speed\":%.2f,\"robots\":%d,\"person_violations\":%d,\"exceptions\":%d,\"lines_pending\":%d,\"plan_fail\":%llu,\"plan_ms_max\":%.2f",
         M.lines_done, M.lines_manual, lines_per_hour_window(now, 300.0 / cfg.time_scale),
         total_h > 0 ? (M.lines_done + M.lines_manual) / total_h : 0.0, M.orders_done, alive, M.restarts, M.collisions,
         M.help_open, M.layer[0], M.layer[1], M.layer[2], M.layer[3], cfg.time_scale, M.min_sep < 1e8 ? M.min_sep : -1.0,
         M.sep_stops, M.lease_holds, M.resyncs, M.batched, cfg.speed_mps, cfg.arm_speed, cfg.robots, M.violations, M.lines_manual, nlines - M.lines_done - M.lines_manual, (unsigned long long)g_ps.failed, g_ps.ms_max);
    tadd(",\"shift\":{\"lines\":%d,\"problem_shelf\":%d,\"orders\":%d,\"restocks\":%d,\"kills\":%d,\"epoch\":%d}",   /* running shift totals, across restarts */
         shift0[0] + M.lines_done, shift0[1] + M.lines_manual, shift0[2] + M.orders_done, shift0[3], shift0[4] + n_kills, cfg.epoch);
    /* v2.1: per arm, the longest tote visit (picks, seconds) over the last 5 sim minutes, open visits included;
     * the 95th percentile of queue waits (seconds a tote waited for its arm) over the same window */
    {
        uint64_t win = (uint64_t)(300.0 / cfg.time_scale * 1e9);
        int vp[8] = { 0 }; float vs[8] = { 0 };
        for (int k = 0; k < VISIT_RING && k < nvisit; k++) if (now - visits[k].t < win && visits[k].arm >= 0 && visits[k].arm < 8) {
            if (visits[k].picks > vp[visits[k].arm]) vp[visits[k].arm] = visits[k].picks;
            if (visits[k].s > vs[visits[k].arm]) vs[visits[k].arm] = visits[k].s;
        }
        for (int i = 0; i < cfg.robots; i++) { const robot_t *r = &r_[i]; if (r->visit_t0 && r->cell >= 0 && r->cell < 8) {
            float sec = (float)((double)(now - r->visit_t0) / 1e9 * cfg.time_scale);
            if (r->visit_picks > vp[r->cell]) vp[r->cell] = r->visit_picks;
            if (sec > vs[r->cell]) vs[r->cell] = sec; } }
        float w[VISIT_RING]; int nw = 0;
        for (int k = 0; k < VISIT_RING && k < nqwait; k++) if (now - qwaits[k].t < win) w[nw++] = qwaits[k].s;
        for (int a = 1; a < nw; a++) { float x = w[a]; int b = a - 1; while (b >= 0 && w[b] > x) { w[b + 1] = w[b]; b--; } w[b + 1] = x; }
        float p95 = nw ? w[(int)(0.95 * (nw - 1))] : 0;
        tadd(",\"visit_picks_max\":[");
        for (int c = 0; c < cfg.ncells && c < 8; c++) tadd("%s%d", c ? "," : "", vp[c]);
        tadd("],\"visit_s_max\":[");
        for (int c = 0; c < cfg.ncells && c < 8; c++) tadd("%s%.0f", c ? "," : "", vs[c]);
        tadd("],\"queue_wait_s_p95\":%.1f,\"queue_waits\":%d", p95, nw);
    }
    tel_end();
}

static void send_ipc(uint64_t now)
{
    vr_ipc_stats_t s;
    static uint64_t last_rx, last_t;
    vr_srv_stats(g_srv, &s);
    double rate = last_t ? (double)(s.rx_msgs - last_rx) / ((double)(now - last_t) / 1e9) : 0;
    last_rx = s.rx_msgs; last_t = now;
    double p50, p99, mx;
    samp_q(&s_react_ms, &p50, &p99, &mx);
    tel_begin("brain", "ipc", now);
    tadd(",\"api\":\"%s\",\"name_attach\":%llu,\"msg_rx\":%llu,\"msg_reply\":%llu,\"reply_err\":%llu,\"disconnect_pulses\":%llu,\"msgs_per_s\":%.0f,"
         "\"stop_react_ms_p50\":%.3f,\"stop_react_ms_max\":%.3f,\"stop_events\":%d,\"robot_late_us_max\":%u",
         vr_ipc_api(), (unsigned long long)s.attach, (unsigned long long)s.rx_msgs, (unsigned long long)s.replies,
         (unsigned long long)s.reply_err, (unsigned long long)s.pulses_disc, rate, p50, mx, s_react_ms.n, late_max_us);
    tel_end();
}

/* ================================================================== collisions + person compliance */
static uint8_t contact[VR_MAX_ROBOTS][VR_MAX_ROBOTS / 8];
/*@region brain.collision_check*/
static void check_safety(uint64_t now)
{
    float xs[VR_MAX_ROBOTS], ys[VR_MAX_ROBOTS]; int st[VR_MAX_ROBOTS], ok[VR_MAX_ROBOTS];
    float px, py; int pon;
    float rx[VR_MAX_ROBOTS], ry[VR_MAX_ROBOTS], rh[VR_MAX_ROBOTS];
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < cfg.robots; i++) {
        /* robots cannot teleport (vr_robot moves at most one period of motion per cycle), so the reported pose is
         * where the robot is, to within one cycle of motion; the age of the newest status is tracked */
        rx[i] = ip_[i].x; ry[i] = ip_[i].y; rh[i] = ip_[i].h; st[i] = ip_[i].rstate; ok[i] = ip_[i].msgs > 0;
        xs[i] = rx[i]; ys[i] = ry[i];
        if (r_[i].alive && ip_[i].connected) {
            double age = (double)(int64_t)(now - ip_[i].rx_ns) / 1e6;
            if (age > M.status_age_max_ms && age < 60000) M.status_age_max_ms = age;
        }
    }
    px = P.x; py = P.y; pon = P.on;
    pthread_mutex_unlock(&g_lock);
    /* turns inside a rack slot ('#') or a parking pocket ('K'): a robot turning in place there sweeps the shelf posts.
     * One count per visit when the heading moves more than 30 degrees from the heading it had on entering. */
    {
        static int rcell[VR_MAX_ROBOTS], counted[VR_MAX_ROBOTS]; static float h0[VR_MAX_ROBOTS]; static int init;
        if (!init) { for (int i = 0; i < VR_MAX_ROBOTS; i++) rcell[i] = -1; init = 1; }
        for (int i = 0; i < cfg.robots; i++) {
            if (!ok[i]) continue;
            int c = map_cell_at(&g_map, rx[i], ry[i]);
            char ch = (c >= 0) ? g_map.g[c] : 0;
            float dcx = c >= 0 ? fabsf(rx[i] - cx(&g_map, c)) : 1, dcy = c >= 0 ? fabsf(ry[i] - cy(&g_map, c)) : 1;
            int inside = (ch == '#' || ch == 'K') && dcx < 0.2f && dcy < 0.2f;     /* well inside the slot */
            if (!inside) { rcell[i] = -1; continue; }
            if (c != rcell[i]) { rcell[i] = c; h0[i] = rh[i]; counted[i] = 0; continue; }
            float e = rh[i] - h0[i];
            while (e > (float)M_PI) e -= 2 * (float)M_PI;
            while (e < -(float)M_PI) e += 2 * (float)M_PI;
            if (!counted[i] && fabsf(e) > 30.0f * (float)M_PI / 180.0f) {
                counted[i] = 1;
                if (ch == '#') { M.rack_turns++; M.rack_turn_by[i]++; } else M.pocket_turns++;
                if (getenv("VR_TURN_DEBUG")) {
                    const robot_t *r = &r_[i]; char pb[200]; int pl = 0;
                    for (int k = 0; k <= r->path.n && k < 8 && pl < 180; k++) pl += snprintf(pb + pl, sizeof pb - pl, " (%d,%d)@%lld", r->path.c[k] % g_map.w, r->path.c[k] / g_map.w, (long long)r->path.s[k]);
                    logf_("TURN %c robot %d cell (%d,%d) h0 %.0f h %.0f task %d ph %d hold %d nt %lld path%s", ch, i, c % g_map.w, c / g_map.w, h0[i] * 57.3f, rh[i] * 57.3f, r->task, r->phase, r->hold, (long long)tick_of(now), pb);
                }
            }
        }
    }
    for (int i = 0; i < cfg.robots; i++) {
        if (!ok[i]) continue;
        for (int j = i + 1; j < cfg.robots; j++) {
            if (!ok[j]) continue;
            float d = hypotf(xs[i] - xs[j], ys[i] - ys[j]);
            if (d < M.min_sep) M.min_sep = d;
            float dr = hypotf(rx[i] - rx[j], ry[i] - ry[j]);
            if (dr < M.min_sep_reported) M.min_sep_reported = dr;
            if (dr < M.min_sep_sec) M.min_sep_sec = dr;
            if (DT.active && dr < DT.min_sep) DT.min_sep = dr;
            int in = d < CONTACT_M, was = (contact[i][j / 8] >> (j % 8)) & 1;
            if (in && !was) {
                M.collisions++;
                contact[i][j / 8] |= (uint8_t)(1 << (j % 8));
                logf_("COLLISION robots %d and %d at %.2f m (%.2f,%.2f)/(%.2f,%.2f)", i, j, d, xs[i], ys[i], xs[j], ys[j]);
                tel_begin("brain", "collision", now); tadd(",\"a\":%d,\"b\":%d,\"d\":%.3f,\"xa\":%.3f,\"ya\":%.3f,\"xb\":%.3f,\"yb\":%.3f", i, j, d, xs[i], ys[i], xs[j], ys[j]); tel_end();
            } else if (!in && was) contact[i][j / 8] &= (uint8_t)~(1 << (j % 8));
        }
        if (pon && r_[i].alive && hypotf(xs[i] - px, ys[i] - py) < cfg.stop_radius && st[i] != VR_R_STOPPED_PERSON && st[i] != VR_R_DOWN) {
            static uint64_t last_v[VR_MAX_ROBOTS];
            if (now - last_v[i] > 1000000000ull) { M.violations++; last_v[i] = now; logf_("PERSON RULE: robot %d within 1.5 m in state %d", i, st[i]); }
        }
    }
}
/*@end*/

static void dump_state(int64_t nt)
{
    for (int i = 0; i < cfg.robots; i++) {
        robot_t *r = &r_[i];
        int e = path_end(r);
        fprintf(stderr, "  r%-3d task %d ph %2d at (%d,%d) goal %s(%d,%d) hold %d fails %d next_try %+lld path_n %d end_s %+lld cell %d tote %d pos (%.2f,%.2f)\n",
                i, r->task, r->phase, e % g_map.w, e / g_map.w, r->goal >= 0 ? "" : "-", r->goal >= 0 ? r->goal % g_map.w : -1,
                r->goal >= 0 ? r->goal / g_map.w : -1, r->hold, r->fails, (long long)(r->next_try - nt), r->path.n,
                (long long)(r->path.s[r->path.n] - nt), r->cell, r->tote, ip_[i].x, ip_[i].y);
    }
    for (int c = 0; c < cfg.ncells; c++)
        fprintf(stderr, "  cell %d state %d committed %d slots %d order_tote %d swap %d robot %d\n", c, cells[c].state, cells[c].committed,
                cells[c].slots, cells[c].order_tote, cells[c].order_robot, cells[c].robot);
}

/* ================================================================== summary */
static void write_summary(uint64_t now)
{
    double el = (double)(now - T0) / 1e9;
    double lh = M.t_first_line ? (M.lines_done + M.lines_manual) / ((double)(now - M.t_first_line) / 1e9 * cfg.time_scale / 3600.0) : 0;
    double a50, a99, amx, b50, b99, bmx, c50, c99, cmx, d50, d99, dmx;
    samp_q(&s_react_ms, &a50, &a99, &amx);
    samp_q(&s_detect_reply_us, &b50, &b99, &bmx);
    samp_q(&s_kill_detect_ms, &c50, &c99, &cmx);
    samp_q(&s_kill_back_ms, &d50, &d99, &dmx);
    uint64_t acc = 0; int p99b = 0;
    for (int b = 0; b < 64; b++) { acc += late_hist[b]; if (acc >= late_total * 0.99) { p99b = b; break; } }
    double lr50 = 0, lr99 = 0, lrmx = 0;
    { samp_t tmp; tmp.n = late_res_n; memcpy(tmp.v, late_res, sizeof(double) * (size_t)late_res_n); samp_q(&tmp, &lr50, &lr99, &lrmx); }
    vr_ipc_stats_t s; vr_srv_stats(g_srv, &s);
    char buf[3200];
    int n = snprintf(buf, sizeof buf,
        "{\"target\":\"%s\",\"ipc\":\"%s\",\"robots\":%d,\"cells\":%d,\"fake_cells\":%d,\"p_fail\":%.3f,\"sim_speed\":%.2f,\"speed_mps\":%.2f,"
        "\"pick_s\":%.2f,\"load_s\":%.2f,\"elapsed_real_s\":%.1f,\"lines_done\":%d,\"lines_manual\":%d,\"orders_done\":%d,"
        "\"lines_per_hour_sim\":%.0f,\"collisions\":%d,\"min_sep_m\":%.3f,\"person_violations\":%d,\"restarts\":%d,"
        "\"layer\":[%d,%d,%d,%d],\"kill_to_detect_ms\":{\"n\":%d,\"p50\":%.2f,\"max\":%.2f},\"kill_to_back_ms\":{\"n\":%d,\"p50\":%.1f,\"max\":%.1f},"
        "\"stop_react_ms\":{\"n\":%d,\"p50\":%.3f,\"p99\":%.3f,\"max\":%.3f},\"stop_detect_to_reply_us\":{\"p50\":%.1f,\"max\":%.1f},"
        "\"robot_late_us\":{\"samples\":%llu,\"p99_upper_bound\":%u,\"max\":%u,\"p50\":%.0f,\"p99\":%.0f,\"over_period\":%llu,\"over_period_frac\":%.5f},"
        "\"ipc_counts\":{\"name_attach\":%llu,\"msg_rx\":%llu,\"msg_reply\":%llu,\"disconnect_pulses\":%llu},"
        "\"plan\":{\"searches\":%llu,\"failed\":%llu,\"ms_mean\":%.3f,\"ms_max\":%.2f,\"fail_why\":{\"no_path\":%llu,\"budget\":%llu,\"nodes\":%llu,\"blocked_in_window\":%llu,\"too_long\":%llu}},\"lane_waits\":%d,"
        "\"sep_stops\":%d,\"lease_holds\":%d,\"resyncs\":%d,\"batched\":%d,\"order_robots\":%d,\"min_sep_reported_m\":%.3f,\"status_age_max_ms\":%.1f,\"motion\":{\"v_max_mps\":%.2f,\"a_max_mps2\":%.2f,\"turn_max_dps\":%.0f},\"lph_window_sim\":%.0f,\"cell_busy\":%.3f,\"robot_busy\":%.3f,\"robot_carrying\":%.3f,\"exceptions\":%d}",
        cfg.target, vr_ipc_api(), cfg.robots, cfg.ncells, cfg.fake_cells, cfg.p_fail, cfg.time_scale, cfg.speed_mps, cfg.pick_s, cfg.load_s,
        el, M.lines_done, M.lines_manual, M.orders_done, lh, M.collisions, M.min_sep < 1e8 ? M.min_sep : -1.0, M.violations, M.restarts,
        M.layer[0], M.layer[1], M.layer[2], M.layer[3], s_kill_detect_ms.n, c50, cmx, s_kill_back_ms.n, d50, dmx,
        s_react_ms.n, a50, a99, amx, b50, bmx, (unsigned long long)late_total, p99b ? (1u << p99b) : 0, late_max_us, lr50, lr99,
        (unsigned long long)late_over_period, late_total ? (double)late_over_period / late_total : 0.0,
        (unsigned long long)s.attach, (unsigned long long)s.rx_msgs, (unsigned long long)s.replies, (unsigned long long)s.pulses_disc,
        (unsigned long long)g_ps.searches, (unsigned long long)g_ps.failed, g_ps.searches ? g_ps.ms_total / g_ps.searches : 0, g_ps.ms_max,
        (unsigned long long)g_ps.fail_nopath, (unsigned long long)g_ps.fail_budget, (unsigned long long)g_ps.fail_nodes, (unsigned long long)g_ps.fail_window, (unsigned long long)g_ps.fail_len,
        M.deadlock_waits, M.sep_stops, M.lease_holds, M.resyncs, M.batched, cfg.order_robots, M.min_sep_reported < 1e8 ? M.min_sep_reported : -1.0, M.status_age_max_ms, mot_v_max / cfg.time_scale, mot_a_max / (cfg.time_scale * cfg.time_scale), mot_w_max / cfg.time_scale,
        lines_per_hour_window(now, 300.0 / cfg.time_scale), M.cell_s > 0 ? M.cell_busy_s / M.cell_s : 0,
        M.robot_s > 0 ? M.robot_busy_s / M.robot_s : 0, M.robot_s > 0 ? M.robot_carry_s / M.robot_s : 0, M.lines_manual);
    printf("SUMMARY %s\n", buf);
    fflush(stdout);
    if (cfg.summary_path[0]) { FILE *f = fopen(cfg.summary_path, "w"); if (f) { fprintf(f, "%s\n", buf); fclose(f); } }
    if (n < 1300) { tel_begin("brain", "summary", now); tadd(",\"s\":%s", buf); tel_end(); }
}

/* ================================================================== main */
static void on_sig(int s) { (void)s; g_stop = 1; }

static void usage(void)
{
    fprintf(stderr,
        "vr_brain [--robots N] [--cells N] [--fake-cells p_fail] [--lines N] [--rate orders_per_min] [--seed S]\n"
        "         [--speed mps] [--sim-speed k] [--pick-s s] [--load-s s] [--manual-s s] [--help-s s (0 = no scripted answers)]\n"
        "         [--hub host:port] [--cmd-port P] [--robot-bin path] [--robot-prio P] [--ipc-prio P]\n"
        "         [--restart-delay-ms ms] [--target linux|qnx-qemu|qnx-pi4] [--duration s] [--summary path] [--quiet]\n");
}

/* ---- fast simulation: intake of cell/world telemetry (logged in shift time; cell picks carry model_ms) ---- */
static int g_intake_fd = -1;
static void intake_poll(void)
{
    if (g_intake_fd < 0) return;
    char buf[2048];
    for (;;) {
        ssize_t n = recv(g_intake_fd, buf, sizeof buf - 1, 0);
        if (n <= 0) break;
        buf[n] = 0;
        while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == ' ')) buf[--n] = 0;
        if (n < 2 || buf[n - 1] != '}') continue;
        if (strstr(buf, "\"src\":\"cell\",\"k\":\"pick\"") || strstr(buf, "\"k\":\"pick\"")) {
            double task, ms, cell;
            if (jnum(buf, "task", &task) && jnum(buf, "cell", &cell) && jnum(buf, "model_ms", &ms) && cell >= 0 && cell < cfg.ncells) {
                cell_t *c = &cells[(int)cell];
                pthread_mutex_lock(&g_lock);
                c->f_model_task = (int)task; c->f_model_ns = (uint64_t)((ms > 0 ? ms : 6000.0) * 1e6);
                pthread_mutex_unlock(&g_lock);
            }
        }
        if (strstr(buf, "\"k\":\"bin\"") || strstr(buf, "\"k\":\"vision\"") || strstr(buf, "\"k\":\"joints\"") || strstr(buf, "\"k\":\"watch\"")) continue;   /* bulky, not needed in the shift log */
        if (g_telf) { buf[n - 1] = 0; fprintf(g_telf, "%s,\"vt\":%llu}\n", buf, (unsigned long long)vr_now_ns()); }
    }
}
#ifdef VR_FAST
/* one 10 ms step of shift time: wait (wall time) only while an arm's answer is needed and not in yet; then advance
 * the clock and run every robot's control step through the same status handler as the QNX IPC thread */
#define FAST_LOOKAHEAD_NS 5000000000ull       /* the shortest modelled pick is 5.2 s (1,459 picks, car_lean): an answer is never needed before this */
static uint64_t fast_stall_spins, fast_ticks;
static void fast_tick(void)
{
    uint64_t t = vr_now_ns() + VR_ROBOT_PERIOD_NS;
    for (int spins = 0;; spins++) {
        intake_poll();
        int stall = 0;
        pthread_mutex_lock(&g_lock);
        for (int ci = 0; ci < cfg.ncells && !stall; ci++) {
            cell_t *c = &cells[ci];
            if (c->robot < 0 || !c->task_t0 || !c->real_connected) continue;
            int have = (c->f_dt == c->task || c->done_task == c->task) && c->f_model_task == c->task;
            if (!have && t > c->task_t0 + FAST_LOOKAHEAD_NS) stall = 1;
        }
        pthread_mutex_unlock(&g_lock);
        if (!stall) break;
        fast_stall_spins++;
        usleep(200);
        if (spins == 50000) logf_("fast: still waiting for an arm's answer after 10 s of wall time");
    }
    vr_fast_set_clock(t);
    fast_ticks++;
    for (int i = 0; i < cfg.robots; i++) {
        if (!falive[i]) continue;
        vr_robot_core_step(&fsim[i], t, 0);
        vr_robot_cmd_t cmd;
        on_robot_status(&fsim[i].st, t, i + 1, 100000 + i, &cmd);
        if (cmd.quit) { falive[i] = 0; continue; }
        vr_robot_core_reply(&fsim[i], &cmd, t);
    }
}
#endif

int main(int argc, char **argv)
{
    g_argc = argc; g_argv = argv;
    cfg.robots = 12; cfg.ncells = 3; cfg.w = 64; cfg.h = 40;
    cfg.speed_mps = 1.5f; cfg.time_scale = 1.0f;
    cfg.fake_cells = 0; cfg.cell_cap = 2; cfg.lane_keep = 2;   /* v2.1 queue cap A/B: cap 2 = -5% (46.0 vs 48.6), queue 1-2 robots, lane wait 6 s vs 48 s */
    cfg.batch_per_tote = 6; cfg.release_s = 0.5; cfg.stock = 6; cfg.epoch = 0; cfg.hold_start_s = 0; cfg.reset_by[0] = 0; cfg.p_fail = 0.15f; cfg.pick_s = 4.0f; cfg.load_s = 2.0f; cfg.manual_s = 15.0f; cfg.help_s = 6.0f; cfg.p_help = 0.9f; cfg.human_assist = 0; cfg.help_timeout_s = VR_HELP_TIMEOUT_S; cfg.order_robots = ORDER_ROBOTS; cfg.batch = 1; cfg.motion = 1;
    cfg.robot_accel = 1.5f; cfg.turn_dps = 180.0f; cfg.arm_speed = 1.8f; cfg.stop_radius = VR_PERSON_STOP_M; snprintf(cfg.grasp, sizeof cfg.grasp, "rule"); snprintf(cfg.scenario, sizeof cfg.scenario, "ecommerce");
    cfg.lines_target = 0; cfg.orders_per_min = 0; cfg.max_lines_per_order = 4; cfg.seed = 1;
    cfg.cmd_port = 9311; cfg.restart_delay_ms = 2000;
    const char *hubenv = getenv("VERRA_HUB");
    snprintf(cfg.hub, sizeof cfg.hub, "%s", hubenv && *hubenv ? hubenv : "127.0.0.1:9310");
    const char *cmdenv = getenv("VERRA_CMD");
    if (cmdenv && strchr(cmdenv, ':')) cfg.cmd_port = atoi(strchr(cmdenv, ':') + 1);
#ifdef __QNXNTO__
    snprintf(cfg.target, sizeof cfg.target, "qnx-qemu");
#else
    snprintf(cfg.target, sizeof cfg.target, "linux");
#endif
    {   /* robot binary next to ours */
        snprintf(cfg.robot_bin, sizeof cfg.robot_bin, "%s", argv[0]);
        char *sl = strrchr(cfg.robot_bin, '/');
        if (sl) snprintf(sl + 1, sizeof cfg.robot_bin - (size_t)(sl + 1 - cfg.robot_bin), "vr_robot");
        else snprintf(cfg.robot_bin, sizeof cfg.robot_bin, "./vr_robot");
    }
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *nx = i + 1 < argc ? argv[i + 1] : NULL;
#define ARG(name) (!strcmp(a, name) && nx && (++i, 1))
        if (ARG("--robots")) cfg.robots = atoi(nx);
        else if (ARG("--cells")) cfg.ncells = atoi(nx);
        else if (ARG("--fake-cells")) { cfg.fake_cells = 1; cfg.p_fail = (float)atof(nx); }
        else if (ARG("--lines")) cfg.lines_target = atoi(nx);
        else if (ARG("--rate")) cfg.orders_per_min = (float)atof(nx);
        else if (ARG("--seed")) cfg.seed = (unsigned)atoi(nx);
        else if (ARG("--speed")) cfg.speed_mps = (float)atof(nx);
        else if (ARG("--sim-speed")) cfg.time_scale = (float)atof(nx);
        else if (ARG("--pick-s")) cfg.pick_s = (float)atof(nx);
        else if (ARG("--load-s")) cfg.load_s = (float)atof(nx);
        else if (ARG("--stock")) cfg.stock = atoi(nx);
        else if (ARG("--restock-skus")) restock_skus = atoi(nx);
        else if (ARG("--starve-s")) starve_s = atof(nx);
        else if (ARG("--restock-pct")) restock_pct = atof(nx);
        else if (ARG("--replenish")) { repl_on = atoi(nx) != 0; }
        else if (ARG("--carry-orders")) carry_orders = atoi(nx) != 0;
        else if (ARG("--lock-floor")) lock_floor = atoi(nx) != 0;
        else if (ARG("--next-order-tote")) { int v = atoi(nx); if (v >= 5000) next_order_tote = v; }   /* order tote ids continue across restarts */
        else if (ARG("--repl-below")) repl_below = atoi(nx);
        else if (ARG("--repl-robots")) repl_max = atoi(nx);
        else if (ARG("--repl-dwell")) repl_dwell_s = atof(nx);
        else if (ARG("--repl-keep")) repl_keep = atoi(nx);
        else if (ARG("--restock-finish")) restock_finish_s = atof(nx);
        else if (ARG("--hold-start-s")) cfg.hold_start_s = (float)atof(nx);   /* v2.1: no robot leaves parking before this (world preload) */           /* v2.1: items per stock tote at start (0 = endless) */
        else if (ARG("--epoch")) cfg.epoch = atoi(nx);           /* v2.1: reset count (set by the reset restart) */
        else if (ARG("--reset-by")) snprintf(cfg.reset_by, sizeof cfg.reset_by, "%s", nx);
        else if (ARG("--reset-auto")) reset_auto_now = atoi(nx);
        else if (ARG("--cell-cap")) cfg.cell_cap = atoi(nx);       /* v2.1: stock-tote robots per arm in flight (0 = no cap) */
        else if (ARG("--lane-keep")) cfg.lane_keep = atoi(nx);     /* v2.1: places at an arm: dock + waiting (0 = whole lane) */
        else if (ARG("--manual-s")) cfg.manual_s = (float)atof(nx);
        else if (ARG("--help-s")) cfg.help_s = (float)atof(nx);
        else if (ARG("--hub")) snprintf(cfg.hub, sizeof cfg.hub, "%s", nx);
        else if (ARG("--tel-file")) snprintf(cfg.tel_file, sizeof cfg.tel_file, "%s", nx);
        else if (ARG("--intake-port")) cfg.intake_port = atoi(nx);
        else if (!strcmp(a, "--auto-retry")) cfg.auto_retry = 1;   /* flag: re-try shelved totes when their kind gets a new program */
        else if (ARG("--schedule")) snprintf(cfg.schedule, sizeof cfg.schedule, "%s", nx);   /* lines "<shift s> <json command>" */
        else if (ARG("--batch-per-tote")) cfg.batch_per_tote = atoi(nx) > 0 ? atoi(nx) : 1;
        else if (ARG("--release-s")) cfg.release_s = atof(nx);
        else if (ARG("--skill")) { if (cfg.nskill_args < 16) snprintf(cfg.skill_args[cfg.nskill_args++], 48, "%s", nx); }   /* kind=program, set at start */
#ifdef VR_FAST
        else if (ARG("--vclock")) vr_fast_set_clock(strtoull(nx, NULL, 10));
        else if (ARG("--vend")) cfg.vend = strtoull(nx, NULL, 10);   /* absolute shift end on the virtual clock (kept across restarts) */
#endif
        else if (ARG("--shift-totals")) sscanf(nx, "%d,%d,%d,%d,%d", &shift0[0], &shift0[1], &shift0[2], &shift0[3], &shift0[4]);   /* all builds: every restart passes it (was fast-only: the QNX brain died at its first restart) */
        else if (ARG("--cmd-port")) cfg.cmd_port = atoi(nx);
        else if (ARG("--robot-bin")) snprintf(cfg.robot_bin, sizeof cfg.robot_bin, "%s", nx);
        else if (ARG("--robot-prio")) cfg.robot_prio = atoi(nx);
        else if (ARG("--ipc-prio")) cfg.ipc_prio = atoi(nx);
        else if (ARG("--main-prio")) cfg.main_prio = atoi(nx);
        else if (ARG("--restart-delay-ms")) cfg.restart_delay_ms = atoi(nx);
        else if (ARG("--target")) snprintf(cfg.target, sizeof cfg.target, "%s", nx);
        else if (ARG("--duration")) cfg.duration_s = (float)atof(nx);
        else if (ARG("--summary")) snprintf(cfg.summary_path, sizeof cfg.summary_path, "%s", nx);
        else if (!strcmp(a, "--quiet")) cfg.quiet++;
        else if (!strcmp(a, "--human-assist")) cfg.human_assist = 1;
        else if (!strcmp(a, "--no-human-assist")) cfg.human_assist = 0;
        else if (ARG("--order-robots")) cfg.order_robots = atoi(nx);
        else if (!strcmp(a, "--no-batch")) cfg.batch = 0;
        else if (ARG("--motion")) cfg.motion = atoi(nx) != 0;
        else if (!strcmp(a, "--telemetry-selftest")) cfg.selftest = 1;
        else if (ARG("--accel")) cfg.robot_accel = (float)atof(nx);
        else if (ARG("--turn-dps")) cfg.turn_dps = (float)atof(nx);
        else if (ARG("--arm-speed")) cfg.arm_speed = (float)atof(nx);
        else if (ARG("--stop-radius")) cfg.stop_radius = (float)atof(nx);
        else if (ARG("--help-timeout")) cfg.help_timeout_s = (float)atof(nx);
        else if (ARG("--grasp")) snprintf(cfg.grasp, sizeof cfg.grasp, "%s", strcmp(nx, "net") ? "rule" : "net");
        else if (ARG("--scenario")) snprintf(cfg.scenario, sizeof cfg.scenario, "%s", nx);
        else if (ARG("--map")) snprintf(cfg.map_path, sizeof cfg.map_path, "%s", nx);
        else if (ARG("--kinds")) snprintf(cfg.kinds_path, sizeof cfg.kinds_path, "%s", nx);
        else { usage(); return 2; }
#undef ARG
    }
    if (cfg.robots < 1 || cfg.robots > VR_MAX_ROBOTS || cfg.ncells < 1 || cfg.ncells > VR_MAX_CELLS || cfg.time_scale <= 0 || cfg.speed_mps <= 0) { usage(); return 2; }
#define CLAMP(v, lo, hi) do { if ((v) < (lo)) (v) = (lo); if ((v) > (hi)) (v) = (hi); } while (0)
    CLAMP(cfg.speed_mps, 0.5f, 3.0f); CLAMP(cfg.robot_accel, 0.3f, 2.0f); CLAMP(cfg.arm_speed, 0.5f, 2.5f);
    CLAMP(cfg.stop_radius, 1.0f, 3.0f); CLAMP(cfg.orders_per_min, 0.0f, 600.0f); CLAMP(cfg.help_timeout_s, 5.0f, 60.0f);
    rng_s ^= (uint64_t)cfg.seed * 0x9E3779B97F4A7C15ull; if (!rng_s) rng_s = 1;
    signal(SIGINT, on_sig); signal(SIGTERM, on_sig); signal(SIGPIPE, SIG_IGN);

    char err[256];
    if (!cfg.map_path[0]) {       /* scenarios/<name>.map: $VERRA_MAP_DIR, next to the binary's tree, or ./scenarios */
        const char *dirs[3] = {getenv("VERRA_MAP_DIR"), NULL, "scenarios"};
        char bindir[256]; snprintf(bindir, sizeof bindir, "%s", argv[0]);
        char *sl = strrchr(bindir, '/'); if (sl) *sl = 0; else snprintf(bindir, sizeof bindir, ".");
        char d1[300]; snprintf(d1, sizeof d1, "%s/../../scenarios", bindir); dirs[1] = d1;
        for (int k = 0; k < 3; k++) {
            if (!dirs[k] || !*dirs[k]) continue;
            snprintf(cfg.map_path, sizeof cfg.map_path, "%s/%s.map", dirs[k], cfg.scenario);
            if (access(cfg.map_path, R_OK) == 0) break;
            cfg.map_path[0] = 0;
        }
        if (!cfg.map_path[0]) { fprintf(stderr, "brain: no floor file for scenario '%s' (looked in $VERRA_MAP_DIR, <bin>/../../scenarios, ./scenarios)\n", cfg.scenario); return 1; }
    }
    if (map_load(&g_map, cfg.map_path, cfg.ncells, err, sizeof err) || map_validate(&g_map, cfg.robots, err, sizeof err)) {
        fprintf(stderr, "brain: floor %s rejected: %s\n", cfg.map_path, err); return 1;
    }
    if (!cfg.kinds_path[0]) {   /* world/scenarios/<scenario>.json (qnx3's SKU -> item kind), found from the floor's folder */
        char d[320]; snprintf(d, sizeof d, "%s", cfg.map_path);
        char *sl = strrchr(d, '/'); if (sl) *sl = 0; else snprintf(d, sizeof d, ".");
        const char *w = getenv("VERRA_WORLD_DIR");
        if (w && *w) snprintf(cfg.kinds_path, sizeof cfg.kinds_path, "%s/%s.json", w, cfg.scenario);
        else snprintf(cfg.kinds_path, sizeof cfg.kinds_path, "%s/../../world/scenarios/%s.json", d, cfg.scenario);
    }
    if (access(cfg.kinds_path, R_OK) != 0) {   /* a floor drawn in the layout builder: use the e-commerce goods */
        char *sl2 = strrchr(cfg.kinds_path, '/');
        if (sl2) snprintf(sl2 + 1, sizeof cfg.kinds_path - (size_t)(sl2 + 1 - cfg.kinds_path), "ecommerce.json");
    }
    load_kinds(cfg.kinds_path);
    schedule_load();
    for (int q = 0; q < cfg.nskill_args; q++) {                 /* --skill kind=program: deployed from the start (a generation's programs) */
        char kd[48]; snprintf(kd, sizeof kd, "%s", cfg.skill_args[q]); char *eq = strchr(kd, '=');
        if (!eq) continue; *eq = 0; int k = kind_index(kd);
        if (k >= 0) { snprintf(skills[k].name, sizeof skills[k].name, "%s", eq + 1); char *v = strrchr(skills[k].name, 'v'); skills[k].version = (v && v > skills[k].name && v[-1] == '_') ? atoi(v + 1) : 0; }
    }
    if (res_init(&g_res, g_map.w * g_map.h)) { fprintf(stderr, "brain: out of memory\n"); return 1; }
    /* the motion model: a start (or a stop) is 2 ticks of constant acceleration over one cell, so cruise speed is
     * capped at sqrt(2 a cell); a 90 degree turn in place takes ceil((90 / turn rate) / tick) ticks */
    if (cfg.turn_dps < 30) cfg.turn_dps = 30;
    if (cfg.turn_dps > 360) cfg.turn_dps = 360;
    cfg.v_eff = fminf(cfg.speed_mps, sqrtf(2.0f * cfg.robot_accel * VR_CELL_M));
    TICK_NS = (uint64_t)(VR_CELL_M / cfg.v_eff / cfg.time_scale * 1e9);
    if (!cfg.motion) { cfg.v_eff = cfg.speed_mps; TICK_NS = (uint64_t)(VR_CELL_M / cfg.v_eff / cfg.time_scale * 1e9); }
    plan_set_motion(cfg.motion ? (int)ceil((90.0 / cfg.turn_dps) / (VR_CELL_M / cfg.v_eff)) : 0);

    /* stock: 90 % of rack slots hold a tote, SKUs round robin */
    for (int i = 0; i < g_map.nslots && ntotes < MAX_TOTES; i++) {
        if (frand() > 0.9) continue;
        tote_t *t = &totes[ntotes];
        t->id = 1000 + ntotes; t->sku = ntotes % VR_SKUS; t->slot = g_map.slots[i]; t->where = 0; t->owner = -1; t->reserved = -1;
        t->stock = cfg.stock > 0 ? cfg.stock : -1; t->shelf = -1; t->shelved = 0;
        ntotes++;
    }
    /* slot index -> cell: slots[] holds cells; slot_acc[] is per index, keep index in tote */
    for (int i = 0; i < ntotes; i++) {
        int cellidx = totes[i].slot;
        for (int k = 0; k < g_map.nslots; k++) if (g_map.slots[k] == cellidx) { totes[i].slot = k; break; }
    }
    for (int i = 0; i < ntotes; i++) totes[i].slot = totes[i].slot;   /* slot is now an index into slots[] */
    task_seq = 1 + (int)(time(NULL) % 1000000) * 100;     /* never reuse a task id a cell may still hold from before a restart */
    for (int c = 0; c < cfg.ncells; c++) { cells[c].order_tote = 0; cells[c].order_robot = -1; cells[c].robot = -1; cells[c].line = -1; cells[c].last_done_task = -1; }

    /* telemetry + command sockets */
    {
        char host[64]; snprintf(host, sizeof host, "%s", cfg.hub);
        char *colon = strrchr(host, ':');
        int port = 9310;
        if (colon) { *colon = 0; port = atoi(colon + 1); }
        tel_fd = socket(AF_INET, SOCK_DGRAM, 0);
        memset(&tel_addr, 0, sizeof tel_addr);
        tel_addr.sin_family = AF_INET; tel_addr.sin_port = htons((uint16_t)port);
        if (inet_pton(AF_INET, host, &tel_addr.sin_addr) != 1) { fprintf(stderr, "brain: bad --hub %s\n", cfg.hub); return 1; }
    }
    int cmd_fd = socket(AF_INET, SOCK_DGRAM, 0);
    {
        struct sockaddr_in a; memset(&a, 0, sizeof a);
        a.sin_family = AF_INET; a.sin_port = htons((uint16_t)cfg.cmd_port); a.sin_addr.s_addr = htonl(INADDR_ANY);
        if (bind(cmd_fd, (struct sockaddr *)&a, sizeof a) < 0) { fprintf(stderr, "brain: cannot bind command port %d: %s\n", cfg.cmd_port, strerror(errno)); return 1; }
        fcntl(cmd_fd, F_SETFL, O_NONBLOCK);
    }
    if (cfg.tel_file[0]) {                         /* fast simulation: telemetry lines to a file, big buffer */
        g_telf = fopen(cfg.tel_file, "a");
        if (!g_telf) { fprintf(stderr, "brain: cannot open %s\n", cfg.tel_file); return 1; }
        setvbuf(g_telf, NULL, _IOFBF, 1 << 20);
    }
    if (cfg.intake_port > 0) {                     /* fast simulation: the cells' and world's telemetry comes in here */
        g_intake_fd = socket(AF_INET, SOCK_DGRAM, 0);
        struct sockaddr_in a; memset(&a, 0, sizeof a);
        a.sin_family = AF_INET; a.sin_port = htons((uint16_t)cfg.intake_port); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        int rb = 8 << 20; setsockopt(g_intake_fd, SOL_SOCKET, SO_RCVBUF, &rb, sizeof rb);
        if (bind(g_intake_fd, (struct sockaddr *)&a, sizeof a) < 0) { fprintf(stderr, "brain: cannot bind intake port %d\n", cfg.intake_port); return 1; }
        fcntl(g_intake_fd, F_SETFL, O_NONBLOCK);
    }

    g_srv = vr_srv_open(vr_ipc_name());
    if (!g_srv) { fprintf(stderr, "brain: cannot attach IPC name %s: %s\n", vr_ipc_name(), strerror(errno)); return 1; }
    T0 = vr_now_ns();
    M.min_sep = 1e9f; M.min_sep_reported = 1e9f; M.min_sep_sec = 1e9f;
    logf_("up: %s, ipc %s name %s, map %dx%d, %d racks slots, %d totes, %d pockets, %d robots, %d cells (%s), tick %.1f ms, sim speed %.2f",
          cfg.target, vr_ipc_api(), vr_ipc_name(), g_map.w, g_map.h, g_map.nslots, ntotes, g_map.npockets, cfg.robots, cfg.ncells,
          cfg.fake_cells ? "fake" : "real", TICK_NS / 1e6, cfg.time_scale);

    exc_slots_init();
    /* robots start parked in pockets; after a Start over each robot is restarted in the pocket it drove to */
    int saved_pk[VR_MAX_ROBOTS]; float saved_x[VR_MAX_ROBOTS], saved_y[VR_MAX_ROBOTS]; int have_saved = 0; static uint8_t pk_used[MAP_MAXC];
    if (cfg.epoch > 0) {
        FILE *pf = fopen("vr_brain_pockets.txt", "r");
        if (pf) { int id, pk; float x, y, h; memset(pk_used, 0, sizeof pk_used);
            for (int i = 0; i < VR_MAX_ROBOTS; i++) saved_pk[i] = -1;
            while (fscanf(pf, "%d %d %f %f %f", &id, &pk, &x, &y, &h) == 5) {
                if (id >= 0 && id < cfg.robots) { saved_x[id] = x; saved_y[id] = y; }
                if (id >= 0 && id < cfg.robots && pk >= 0 && pk < g_map.w * g_map.h && g_map.g[pk] == 'K' && !pk_used[pk]) {
                    pk_used[pk] = 1; saved_pk[id] = pk; spawn_h[id] = h; have_saved++; } }
            fclose(pf); }
    }
    if (have_saved)                       /* a robot that was not home (a forced Start over) gets the free pocket nearest to where it stood,
                                           * never one another robot holds: two robots must not start in the same cell */
        for (int i = 0; i < cfg.robots; i++) if (saved_pk[i] < 0) {
            int best = -1; float bd = 1e9f;
            for (int k = 0; k < g_map.npockets; k++) { int pc = g_map.pockets[k]; if (pk_used[pc]) continue;
                float dx = cx(&g_map, pc) - saved_x[i], dy = cy(&g_map, pc) - saved_y[i], d = dx * dx + dy * dy; if (d < bd) { bd = d; best = pc; } }
            if (best >= 0) { pk_used[best] = 1; saved_pk[i] = best; logf_("restart: robot %d was not home; it starts in free pocket (%d,%d)", i, best % g_map.w, best / g_map.w); }
        }
    for (int i = 0; i < cfg.robots; i++) {
        robot_t *r = &r_[i];
        r->id = i; r->pocket = (have_saved && saved_pk[i] >= 0) ? saved_pk[i] : g_map.pockets[i]; pocket_owner[r->pocket] = (int16_t)i;
        r->path.n = 0; r->path.c[0] = r->pocket; r->path.s[0] = 0; r->path.prof[0] = PROF_WAIT; r->path.face[0] = 0;
        r->goal = -1; r->line = -1; r->cell = -1; r->end_action = VR_R_IDLE; r->xlane = -1; r->detour_for = -1;
        res_park(&g_res, r->pocket, 0, i);
        ip_[i].x = cx(&g_map, r->pocket); ip_[i].y = cy(&g_map, r->pocket);
        /* spawn exactly at the saved pose when it is inside its pocket, so nothing jumps at the restart */
        if (have_saved && saved_pk[i] == r->pocket && fabsf(saved_x[i] - ip_[i].x) < 0.3f && fabsf(saved_y[i] - ip_[i].y) < 0.3f) { ip_[i].x = saved_x[i]; ip_[i].y = saved_y[i]; }
        publish(r);
    }
    if (have_saved) logf_("restart: %d robots restarted in the pockets they parked in", have_saved);
    if (cfg.main_prio > 0) {   /* the planner thread above background work, below the robot loops and the message thread */
        struct sched_param sp = { .sched_priority = cfg.main_prio };
        if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) != 0) fprintf(stderr, "brain: main thread SCHED_FIFO %d refused\n", cfg.main_prio);
    }
    if (cfg.selftest) {
        /* unit test: every telemetry kind at its worst case must fit one datagram (TEL_MAX bytes) */
        uint64_t now = vr_now_ns();
        for (int i = 0; i < cfg.robots; i++) { ip_[i].x = 47.625f; ip_[i].y = 29.625f; ip_[i].h = -3.14159f; r_[i].tote = 5999; ip_[i].late_us = 999999; ip_[i].msgs = 1; }
        totes_dirty = 1;
        for (int i = 0; i < ntotes; i++) { totes[i].where = (i % 3 == 0) ? 1 : 0; totes[i].owner = i % cfg.robots; }
        send_map(now); send_robots(now); send_totes(now, 1); send_totes(now, 0); send_procs(now, 1.0); send_metric(now); send_ipc(now);
        for (int k = 0; k < 4; k++) { watch_id[k] = k; watch_until[k] = now + 1000000000ull; }
        send_watch(now);
        tel_begin("brain", "safety", now);
        tadd(",\"motion\":{\"v_max_mps\":%.2f,\"a_max_mps2\":%.2f,\"turn_max_dps\":%.0f,\"v_spec\":%.2f,\"a_spec\":%.2f,\"turn_spec_dps\":%.0f}", 99.99, 99.99, 9999.0, 9.99, 9.99, 999.0);
        tadd(",\"min_sep_m\":%.3f,\"sep_stops\":%d,\"person_stops\":%d,\"last_person_reaction_ms\":%.2f,\"contacts\":%d,\"lease_holds\":%d,\"status_age_max_ms\":%.1f,\"rack_turns\":%d,\"pocket_turns\":%d", 9.999, 999999, 999999, 9999.99, 999999, 999999, 99999.9, 999999, 999999);
        tel_end();
        char why[200]; memset(why, 'x', 150); why[150] = 0;
        trace(cfg.robots - 1, "stop_person", "brain.person_stop", "%s", why);
        /* a long route: 60 corners */
        tel_begin("brain", "route", now); tadd(",\"robot\":%d,\"goal\":[47.625,29.625],\"steps\":%d,\"waits\":%d,\"path\":[[47.625,29.625]", 255, 420, 420);
        for (int k = 0; k < 59; k++) tadd(",[%.2f,%.2f]", 47.625 - k * 0.75, 29.625); tadd("]"); tel_end();
        printf("TELEMETRY SELFTEST %s: largest datagram %d B (%s), limit %d B, oversize %d (8 arms? %d, outbound docks %d, robots %d)\n",
               tel_too_long ? "FAIL" : "PASS", tel_max_seen, tel_max_kind, TEL_MAX, tel_too_long, cfg.ncells, g_map.nouts, cfg.robots);
        return tel_too_long ? 1 : 0;
    }
    pthread_t th;
    pthread_create(&th, NULL, ipc_thread, NULL);
    for (int i = 0; i < cfg.robots; i++) {
        r_[i].pid = spawn_robot(i, ip_[i].x, ip_[i].y, spawn_h[i]);
        r_[i].kill_ns = vr_now_ns();     /* spawn time: "back" for the first start */
    }

    uint64_t last_totes_delta = 0, last_robots = 0, last_metric = 0, last_map = 0, last_person = 0, last_totes = 0, last_safety = 0, last_loop = vr_now_ns();
    uint64_t next_order_t = 0;
    int64_t last_tick = -1;
    int started = 0;
    uint64_t t_start_wait = vr_now_ns();

    while (!g_stop) {
#ifdef VR_FAST
        fast_tick();
        pthread_mutex_lock(&g_lock);
#else
        intake_poll();
        pthread_mutex_lock(&g_lock);
        struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_nsec += 5000000; if (ts.tv_nsec >= 1000000000) { ts.tv_sec++; ts.tv_nsec -= 1000000000; }
        pthread_cond_timedwait(&g_cond, &g_lock, &ts);
#endif
        /* collect IPC events */
        int ev_up[VR_MAX_ROBOTS], ev_gone[VR_MAX_ROBOTS], pst[VR_MAX_ROBOTS]; float ppx[VR_MAX_ROBOTS], ppy[VR_MAX_ROBOTS]; uint64_t prx[VR_MAX_ROBOTS], gns[VR_MAX_ROBOTS], uns[VR_MAX_ROBOTS];
        float lx[VR_MAX_ROBOTS], ly[VR_MAX_ROBOTS];
        static int sep_seen[VR_MAX_ROBOTS], lease_seen[VR_MAX_ROBOTS];
        int sep_new[VR_MAX_ROBOTS], sep_by[VR_MAX_ROBOTS], lease_new[VR_MAX_ROBOTS];
        for (int i = 0; i < cfg.robots; i++) {
            sep_new[i] = ip_[i].sep_events - sep_seen[i]; sep_seen[i] = ip_[i].sep_events; sep_by[i] = ip_[i].sep_by;
            lease_new[i] = ip_[i].lease_events - lease_seen[i]; lease_seen[i] = ip_[i].lease_events;
            ev_up[i] = ip_[i].ev_up; ev_gone[i] = ip_[i].ev_gone; ip_[i].ev_up = ip_[i].ev_gone = 0;
            pst[i] = ip_[i].pstop; ppx[i] = ip_[i].px; ppy[i] = ip_[i].py; prx[i] = ip_[i].trig_rx;
            gns[i] = ip_[i].gone_ns; uns[i] = ip_[i].up_ns; lx[i] = ip_[i].x; ly[i] = ip_[i].y;
        }
        pthread_mutex_unlock(&g_lock);

        uint64_t now = vr_now_ns();
        float dt = (float)((now - last_loop) / 1e9); last_loop = now;
        for (int i = 0; i < cfg.robots; i++) {
            if (sep_new[i] > 0) { M.sep_stops += sep_new[i]; trace(i, "sep_stop", "brain.separation", "robot %d waits: robot %d is too close ahead", i, sep_by[i]); }
            if (lease_new[i] > 0) { M.lease_holds += lease_new[i]; trace(i, "lease_hold", "robot.hold", "robot %d holds still: no word from the brain for %d ms", i, 30); }
        }
        int64_t nt = tick_of(now);

        /* commands */
        for (int k = 0; k < 32; k++) {
            char buf[1500]; struct sockaddr_in from; socklen_t fl = sizeof from;
            ssize_t n = recvfrom(cmd_fd, buf, sizeof buf - 1, 0, (struct sockaddr *)&from, &fl);
            if (n <= 0) break;
            buf[n] = 0;
            g_cmd_local = fl >= (socklen_t)sizeof from && from.sin_family == AF_INET && (ntohl(from.sin_addr.s_addr) >> 24) == 127;
            handle_cmd(buf, now);
            g_cmd_local = 1;
        }

        /* process lifecycle */
        for (int i = 0; i < cfg.robots; i++) {
            robot_t *r = &r_[i];
            if (ev_gone[i]) {
                double det = (r->kill_issued && r->kill_ns) ? (double)(gns[i] - r->kill_ns) / 1e6 : -1;   /* killed from outside: no kill time to measure from */
                r->kill_issued = 0;
                if (r->killed_by_cmd && det >= 0) samp_add(&s_kill_detect_ms, det);
                logf_("robot_down: robot %d pid %d, disconnect seen %.2f ms after kill", i, (int)r->pid, det);
                if (det >= 0) trace(i, "down", "brain.restart", "robot %d's process died; %s reported it %.1f ms later; restarting it", i,
                      strcmp(vr_ipc_api(), "qnx-native") ? "Linux" : "QNX", det);
                else trace(i, "down", "brain.restart", "robot %d's process died; restarting it", i);
                n_kills++; tel_begin("brain", "robot_down", now); tadd(",\"robot\":%d,\"pid\":%d,\"via\":\"%s\",\"down_s\":%.1f", i, (int)r->pid,
                    vr_ipc_api(), (r->down_ms > 0 ? r->down_ms : cfg.restart_delay_ms) / 1000.0);
                if (det >= 0) tadd(",\"detect_ms\":%.3f", det); else tadd(",\"killed_by\":\"outside\""); tel_end();
                r->alive = 0;
                r->down_ns = gns[i];
                r->detect_ms = det;
                if (r->hold != HOLD_DOWN) {
                    if (r->hold) { r->hold = HOLD_DOWN; }
                    else enter_hold(r, HOLD_DOWN, lx[i], ly[i], gns[i], nt);
                }
                r->respawn_at = now + (uint64_t)(r->down_ms > 0 ? r->down_ms : cfg.restart_delay_ms) * 1000000ull;
            }
            if (ev_up[i]) {
                int first = !started || !r->down_ns;
                r->alive = 1; r->up_since = uns[i] ? uns[i] : now;
                if (!first) r->nrestarts++;
                if (!first) {
                    double back = (double)(uns[i] - r->kill_ns) / 1e6;
                    if (r->killed_by_cmd) samp_add(&s_kill_back_ms, back);
                    M.restarts++;
                    logf_("robot_up: robot %d pid %d back %.1f ms after kill", i, (int)r->pid, back);
                    trace(i, "restart", "brain.restart", "robot %d is back: its new process checked in %.1f s after the crash", i, back / 1000.0);
                    tel_begin("brain", "robot_up", now);
                    tadd(",\"robot\":%d,\"pid\":%d,\"back_ms\":%.1f,\"kill_to_detect_ms\":%.3f,\"kill_to_back_ms\":%.1f,\"restart_delay_ms\":%d,\"via\":\"%s\"",
                         i, (int)r->pid, back, r->detect_ms, back, cfg.restart_delay_ms, vr_ipc_api());
                    tel_end();
                    if (DT.active && DT.victim == i) {    /* what the others did while it stood there */
                        tel_begin("brain", "detour", now);
                        tadd(",\"around\":%d,\"down_s\":%.1f,\"replanned\":%d,\"went_around\":%d,\"waited\":%d,\"longest_wait_s\":%.1f,\"contacts\":%d,\"min_sep_m\":%.3f",
                             i, (double)(now - DT.t0) / 1e9 * cfg.time_scale, DT.replanned, DT.around, DT.waited, DT.max_wait_s, M.collisions - DT.contacts0, DT.min_sep < 1e8f ? DT.min_sep : -1.0f);
                        tel_end();
                        logf_("detour: around robot %d: %d re-planned, %d went around, %d waited (longest %.1f s), %d contacts, closest %.3f m",
                              i, DT.replanned, DT.around, DT.waited, DT.max_wait_s, M.collisions - DT.contacts0, DT.min_sep);
                        DT.active = 0;
                    }
                    r->down_ms = 0;
                    r->killed_by_cmd = 0; r->down_ns = 0;
                }
            }
            if (r->respawn_at && now >= r->respawn_at) {
                int st; waitpid(r->pid, &st, WNOHANG);
                r->pid = spawn_robot(i, r->hx, r->hy, 0);
                r->respawn_at = 0;
                logf_("respawn: robot %d new pid %d", i, (int)r->pid);
            }
            if (r->hold == HOLD_DOWN && r->alive && !r->respawn_at) {
                if (P.on && hypotf(r->hx - P.x, r->hy - P.y) < R_RESUME) r->hold = HOLD_PERSON;
                else leave_hold(r, nt);
            }
        }
        { int st; while (waitpid(-1, &st, WNOHANG) > 0) { } }

        /* person */
        if (now - last_person > 20000000ull || P.on) person_step(now, dt);
        for (int i = 0; i < cfg.robots; i++) {
            robot_t *r = &r_[i];
            if (pst[i] && r->hold == HOLD_NONE && r->alive) enter_hold(r, HOLD_PERSON, ppx[i], ppy[i], prx[i], nt);
            if (r->hold == HOLD_PERSON && (!P.on || hypotf(r->hx - P.x, r->hy - P.y) > R_RESUME)) {
                pthread_mutex_lock(&g_lock); ip_[i].pstop = 0; ip_[i].confirm_wait = 0; pthread_mutex_unlock(&g_lock);
                leave_hold(r, nt);
            }
        }

        /* plan vs reality: a robot more than 0.30 m from where its plan says is re-synced (only on fresh status) */
        if (started) {
            for (int i = 0; i < cfg.robots; i++) {
                robot_t *r = &r_[i];
                if (!r->alive || r->hold || r->respawn_at || now - ip_[i].rx_ns > 50000000ull) continue;
                float ex, ey; plan_pos(r, now, &ex, &ey);
                float lag = hypotf(ip_[i].x - ex, ip_[i].y - ey);
                if (lag > 0.30f && lag < g_map.w * VR_CELL_M + g_map.h * VR_CELL_M) {
                    trace(i, "resync", "brain.resync", "robot %d fell %.1f m behind its plan; it restarts from where it is", i, lag);
                    enter_hold_phys(r, ip_[i].x, ip_[i].y, nt);
                }
            }
            for (int i = 0; i < cfg.robots; i++) {
                robot_t *r = &r_[i];
                if (r->hold != HOLD_LAG) continue;
                if (P.on && hypotf(r->hx - P.x, r->hy - P.y) < R_RESUME) continue;
                r->hx = ip_[i].x; r->hy = ip_[i].y;         /* resume from the freshest pose */
                leave_hold(r, nt);
            }
        }

        if (!started) {
            int up = 0;
            for (int i = 0; i < cfg.robots; i++) up += r_[i].alive;
            if (up == cfg.robots || now - t_start_wait > 20000000000ull) {
                started = 1;
                logf_("start: %d of %d robot processes connected in %.1f ms", up, cfg.robots, (now - t_start_wait) / 1e6);
                tel_begin("brain", "start", now); tadd(",\"robots_up\":%d,\"robots\":%d,\"connect_ms\":%.1f,\"epoch\":%d", up, cfg.robots, (now - t_start_wait) / 1e6, cfg.epoch); tel_end();
                {   /* v2.1: the world must run the brain's scenario and seed (its goods are what the arms pick) */
                    char wm[160]; snprintf(wm, sizeof wm, "{\"cmd\":\"scenario\",\"name\":\"%s\",\"robots\":%d,\"seed\":%u,\"by\":\"brain\"}", cfg.scenario, cfg.robots, cfg.seed);
                    world_send(wm);
                    logf_("world told: scenario %s seed %u (%d stock totes, ids %d-%d)", cfg.scenario, cfg.seed, ntotes, 1000, 1000 + ntotes - 1);
                }
                if (cfg.epoch > 0) {                     /* after a Start over: skills as deployed, then announce the new epoch */
                    FILE *f = fopen("vr_brain_skills.txt", "r"); char kd[32], nm[32];
                    if (f) { while (fscanf(f, "%31s %31s", kd, nm) == 2) { int k = kind_index(kd); if (k >= 0) { snprintf(skills[k].name, sizeof skills[k].name, "%s", nm);
                                 char *v = strrchr(skills[k].name, 'v'); skills[k].version = (v && v > skills[k].name && v[-1] == '_') ? atoi(v + 1) : 0; tel_skill(k, now, 0, NULL); } } fclose(f); }
                    tel_begin("brain", "reset", now); waiting_start = strcmp(cfg.reset_by, "restock") != 0;
                    wait_auto_ns = reset_auto_now > 0 ? now + (uint64_t)(reset_auto_now / cfg.time_scale * 1e9) : UINT64_MAX;   /* 0: stay parked until Start work */
                    tadd(",\"epoch\":%d,\"by\":\"%s\",\"phase\":\"done\"", cfg.epoch, cfg.reset_by[0] ? cfg.reset_by : "operator");
                    if (waiting_start) tadd(",\"waiting\":true,\"auto_s\":%d", reset_auto_now);
                    tel_end();
                    if (!waiting_start) { tel_begin("brain", "reset", now); tadd(",\"epoch\":%d,\"phase\":\"working\",\"by\":\"%s\"", cfg.epoch, cfg.reset_by[0] ? cfg.reset_by : "operator"); tel_end(); }
                    logf_("reset done: epoch %d (%s)", cfg.epoch, cfg.reset_by); last_reset_ns = now;
                }
                {   FILE *bf = cfg.epoch > 0 ? fopen("vr_brain_backlog.txt", "r") : NULL; int nb = 0, nl = 0;   /* carried open orders first, oldest first */
                    if (bf) { unsigned long long tn; int m;
                              while (fscanf(bf, "%llu %d", &tn, &m) == 2 && m > 0 && m <= 8) { int sk[8], ok = 1; for (int k = 0; k < m; k++) if (fscanf(bf, "%d", &sk[k]) != 1 || sk[k] < 0 || sk[k] >= VR_SKUS) ok = 0;
                                  if (!ok) break; g_order_carried_t = tn; if (new_order(sk, m) > 0) { nb++; nl += m; lines_generated += m; } g_order_carried_t = 0; }
                              fclose(bf); remove("vr_brain_backlog.txt");
                              tel_begin("brain", "backlog", now); tadd(",\"ev\":\"restored\",\"orders\":%d,\"lines\":%d", nb, nl); tel_end();
                              logf_("start: %d open orders (%d lines) carried from the last epoch", nb, nl); } }
                next_order_t = now; started_ns = now;
                send_map(now); last_map = now;
            }
        }

        /* orders */
        if (started && !waiting_start && cfg.orders_per_min > 0 && now >= next_order_t && (cfg.lines_target == 0 || lines_generated < cfg.lines_target)) {
            int skus[8], n = 1 + (int)(frand() * cfg.max_lines_per_order);
            if (cfg.lines_target && lines_generated + n > cfg.lines_target) n = cfg.lines_target - lines_generated;
            int m = 0;
            for (int k = 0; k < n; k++) {          /* v2.1: only SKUs that still have items on the floor */
                for (int tries = 0; tries < 24; tries++) {
                    int sk = (int)(frand() * VR_SKUS), dup = 0;
                    for (int q = 0; q < m; q++) dup += skus[q] == sk;
                    if (sku_left(sk) - dup > 0) { skus[m++] = sk; break; }
                }
            }
            if (m < n) {                           /* lines the customer asked for that no tote can fill: counted, told once a shift-minute */
                static uint64_t so_lines, so_told; so_lines += (uint64_t)(n - m);
                if (now - so_told >= 60000000000ull) { so_told = now; tel_begin("brain", "stockout", now); tadd(",\"lines_total\":%llu", (unsigned long long)so_lines); tel_end(); }
            }
            n = m;
            starve_since = m > 0 ? 0 : (starve_since ? starve_since : now);   /* no SKU left to order: the floor is starved */
            if (n > 0 && !reset_phase && new_order(skus, n) > 0) lines_generated += n;
            next_order_t = now + (uint64_t)(60.0 / cfg.orders_per_min / cfg.time_scale * 1e9);
        }

        /* utilisation: what binds lines/hour */
        if (started && dt > 0 && dt < 1) {
            for (int c = 0; c < cfg.ncells; c++) { M.cell_s += dt; if (cells[c].state != VR_C_IDLE) M.cell_busy_s += dt; }
            for (int i = 0; i < cfg.robots; i++) { M.robot_s += dt; if (r_[i].task != TK_IDLE) M.robot_busy_s += dt; if (r_[i].tote) M.robot_carry_s += dt; }
        }
        /* cells */
        for (int c = 0; c < cfg.ncells; c++) { if (cfg.fake_cells) fake_cell_step(c, now); else real_cell_step(c, now); }

        /* once per tick: zone, dispatch; every loop: task machine (planning only at boundaries it needs) */
        if (started && nt != last_tick) {
            last_tick = nt;
            zone_update(nt);
            if (started) schedule_tick(now,
#ifdef VR_FAST
                                       1000000000000ull
#else
                                       T0
#endif
                                       );
            if (cfg.orders_per_min >= 0) dispatch(nt);
            if (reset_phase) reset_step(now, nt);
        }
        if (started) {
            /* robots that waited longest plan first */
            static int rr;
            for (int k = 0; k < cfg.robots; k++) robot_step(&r_[(rr + k) % cfg.robots], nt, now);
            rr = (rr + 1) % cfg.robots;
        }
        for (int i = 0; i < cfg.robots; i++) if (r_[i].dirty) publish(&r_[i]);

        /* telemetry */
        if (now - last_safety >= 100000000ull) { check_safety(now); last_safety = now; }
#ifdef VR_FAST
        if (now - last_robots >= 1000000000ull) { send_robots(now); last_robots = now; }    /* fast shift log: poses at 1 Hz */
#else
        if (now - last_robots >= 100000000ull) { send_robots(now); send_watch(now); last_robots = now; }
#endif
        if (P.on && now - last_person >= 100000000ull) {     /* 10 Hz while the person is on the floor */
            tel_begin("brain", "person", now);
            tadd(",\"x\":%.3f,\"y\":%.3f,\"heading\":%.0f,\"moving\":%s,\"stop_at_m\":%.2f,\"resume_at_m\":%.2f", P.x, P.y, P.heading, (P.vx != 0 || P.vy != 0) ? "true" : "false", R_TRIG, R_RESUME);
            tel_end(); last_person = now;
        }
        if (now - last_metric >= 1000000000ull) {
            static uint64_t last_mtel; int mtel = now - last_mtel >= FASTX(10000000000ull, 0ull);
            if (mtel) { send_metric(now); send_ipc(now); last_mtel = now; }
            last_metric = now;
            if (waiting_start && now >= wait_auto_ns) { waiting_start = 0; tel_begin("brain", "reset", now); tadd(",\"epoch\":%d,\"phase\":\"working\",\"auto\":true", cfg.epoch); tel_end(); logf_("start: nobody pressed Start work for %d s, starting", reset_auto_now); }
            /* v2.1: floor stock under 10 % of the start: the same physical Start over, by "restock" */
            if (restock_draining) {        /* finishing the lines in work, then home */
                int inwork = 0; for (int li = line_head; li < nlines; li++) inwork += lines[li].state == 1;
                if (inwork == 0 || now >= restock_drain_until) {
                    restock_draining = 0; tel_begin("brain", "restock_drain", now); tadd(",\"left_in_work\":%d", inwork); tel_end(); begin_reset("restock", now); }
            } else if (started && !reset_phase && cfg.stock > 0) { int st0, st = stock_total(&st0); int nsku = 0; if (restock_skus > 0) for (int q = 0; q < VR_SKUS; q++) nsku += sku_left(q) > 0;
              int low = st0 > 0 && st * 100.0 < restock_pct * st0;
              if (low || (starve_since && (double)(now - starve_since) > starve_s * 1e9) || (restock_skus > 0 && nsku < restock_skus)) {
                snprintf(reset_why, sizeof reset_why, "%s", low ? "pickable stock under the threshold" : (restock_skus > 0 && nsku < restock_skus) ? "few SKUs left to order" : "no SKU with stock for the wait");
                reset_starved_s = starve_since ? (double)(now - starve_since) / 1e9 * cfg.time_scale : 0; starve_since = 0;
                if (restock_finish_s > 0) { restock_draining = 1; restock_drain_until = now + (uint64_t)(restock_finish_s / cfg.time_scale * 1e9); }
                else begin_reset("restock", now); } }
            /* v2.1 self-check: no tote may stand at an arm's dock for more than 120 s (once per visit) */
            for (int i = 0; i < cfg.robots; i++) {
                robot_t *r = &r_[i];
                if (r->visit_t0 && (r->task != TK_LINE || r->phase != PH_PICK)) { r->visit_t0 = 0; r->visit_picks = 0; r->visit_flag = 0; continue; }
                if (!r->visit_t0 || r->visit_flag) continue;
                double sec = (double)(now - r->visit_t0) / 1e9 * cfg.time_scale;
                double idle = (double)(now - (r->visit_last ? r->visit_last : r->visit_t0)) / 1e9 * cfg.time_scale;
                /* a slow arm doing its <= 6 picks is fine; a tote over 120 s at the dock with no pick for 60 s is stuck */
                if (sec > 120.0 && (idle > 60.0 || r->visit_picks > BATCH_PER_TOTE)) {
                    r->visit_flag = 1;
                    logf_("SELF-CHECK: robot %d's tote %d has stood at arm %d for %.0f s (%d picks)", i, r->tote, r->cell, sec, r->visit_picks);
                    tel_begin("brain", "error", now);
                    tadd(",\"what\":\"tote at dock over 120 s\",\"robot\":%d,\"arm\":%d,\"tote\":%d,\"s\":%.0f,\"picks\":%d,\"idle_s\":%.0f", i, r->cell, r->tote, sec, r->visit_picks, idle);
                    tel_end();
                }
            }
            if (mtel) {
            tel_begin("brain", "safety", now);
            tadd(",\"motion\":{\"v_max_mps\":%.2f,\"a_max_mps2\":%.2f,\"turn_max_dps\":%.0f,\"v_spec\":%.2f,\"a_spec\":%.2f,\"turn_spec_dps\":%.0f}",
                 mot_v_max / cfg.time_scale, mot_a_max / (cfg.time_scale * cfg.time_scale), mot_w_max / cfg.time_scale, cfg.v_eff, cfg.robot_accel, cfg.turn_dps);
            tadd(",\"min_sep_m\":%.3f,\"sep_stops\":%d,\"person_stops\":%d,\"last_person_reaction_ms\":%.2f,\"contacts\":%d,\"lease_holds\":%d,\"status_age_max_ms\":%.1f,\"rack_turns\":%d,\"pocket_turns\":%d",
                 M.min_sep_sec < 1e8 ? M.min_sep_sec : -1.0, M.sep_stops, M.person_stops, M.last_react_ms, M.collisions, M.lease_holds, M.status_age_max_ms, M.rack_turns, M.pocket_turns);
            tel_end();
            M.min_sep_sec = 1e9f;
            }
            static int last_progress_lines = -1; static uint64_t last_progress_t;
            if (M.lines_done + M.lines_manual != last_progress_lines) { last_progress_lines = M.lines_done + M.lines_manual; last_progress_t = now; }
            else if (started && nlines > last_progress_lines && now - last_progress_t > 20000000000ull) {
                logf_("STALL: no line finished for 20 s; state:"); dump_state(nt); last_progress_t = now;
            }
            if (!cfg.quiet) {
                int alive = 0; for (int i = 0; i < cfg.robots; i++) alive += r_[i].alive;
                logf_("lines %d+%d manual / %d, lph %.0f, alive %d, coll %d, minsep %.2f, plan fail %llu max %.1f ms, help %d",
                      M.lines_done, M.lines_manual, nlines, lines_per_hour_window(now, 300.0 / cfg.time_scale), alive, M.collisions,
                      M.min_sep < 1e8 ? M.min_sep : -1, (unsigned long long)g_ps.failed, g_ps.ms_max, M.help_open);
            }
        }
        if (now - last_totes >= FASTX(60000000000ull, 5000000000ull)) { send_totes(now, 1); last_totes = now; }
        else if (totes_dirty && now - last_totes_delta >= FASTX(5000000000ull, 1000000000ull)) { send_totes(now, 0); last_totes_delta = now; }   /* changed totes, <= 1/s */
        if (now - last_map >= FASTX(600000000000ull, 5000000000ull)) { send_map(now); last_map = now; }
        { static uint64_t last_procs; if (now - last_procs >= FASTX(3600000000000ull, 2000000000ull)) { send_procs(now, last_procs ? (now - last_procs) / 1e9 : 0); last_procs = now; } }

        if (g_restart) break;
        if (cfg.lines_target && M.lines_done + M.lines_manual >= cfg.lines_target) { logf_("target of %d lines reached", cfg.lines_target); break; }
#ifdef VR_FAST
        if (!cfg.vend && cfg.duration_s > 0) cfg.vend = T0 + (uint64_t)(cfg.duration_s * 1e9);
        if (cfg.vend && now >= cfg.vend) { logf_("shift end reached (fast: %llu ticks, waited for arms %.1f s of wall time)", (unsigned long long)fast_ticks, fast_stall_spins * 0.0002); break; }
#else
        if (cfg.duration_s > 0 && (now - T0) / 1e9 > cfg.duration_s) { logf_("duration reached"); break; }
#endif
    }

    uint64_t now = vr_now_ns();
    write_summary(now);
    /* tell every robot to quit, then make sure */
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < cfg.robots; i++) pub_[i].quit = 1;
    pthread_mutex_unlock(&g_lock);
    usleep(300000);
    g_stop = 1;
    for (int i = 0; i < cfg.robots; i++) if (r_[i].pid > 0) kill(r_[i].pid, SIGTERM);
    usleep(100000);
    { int st; while (waitpid(-1, &st, WNOHANG) > 0) { } }
    pthread_join(th, NULL);
    vr_srv_close(g_srv);
    if (g_restart) {
#ifdef VR_FAST
        {   /* a restart in place keeps shift time: the new image continues the virtual clock and the shift end */
            int n = 0; while (g_exec_args[n]) n++;
            char b1[32], b2[32]; snprintf(b1, sizeof b1, "%llu", (unsigned long long)vr_now_ns()); snprintf(b2, sizeof b2, "%llu", (unsigned long long)cfg.vend);
            if (n < 90) { g_exec_args[n++] = strdup("--vclock"); g_exec_args[n++] = strdup(b1); if (cfg.vend) { g_exec_args[n++] = strdup("--vend"); g_exec_args[n++] = strdup(b2); } g_exec_args[n] = NULL; }
        }
#endif
        if (g_telf) { fflush(g_telf); fclose(g_telf); g_telf = NULL; }   /* the new image reopens it (append) */
        if (g_intake_fd >= 0) { close(g_intake_fd); g_intake_fd = -1; }  /* or the new image cannot bind the intake port */
        close(tel_fd); close(cmd_fd);
        fflush(NULL);
#ifdef __QNXNTO__
        execv(g_exec_args[0], g_exec_args);
#else
        execv("/proc/self/exe", g_exec_args);
#endif
        fprintf(stderr, "brain: restart exec failed: %s\n", strerror(errno));
        return 1;
    }
    return 0;
}
