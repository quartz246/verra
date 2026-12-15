/* SPDX-License-Identifier: MIT
 * vr_cell - one picking cell of Verra. Runs on QNX 8.0 (also builds on Linux for development).
 *
 *   vr_cell --cell N [--grasp rule|net] [--motion rt|fast|none] [--speed S] [--program FILE]
 *           [--no-help] [--prio P] [--quiet]
 *
 * Client of vr_brain (verra.h structs over QNX native message passing; UNIX datagrams on Linux).
 * On PICK: asks the (simulated) 3D camera for a frame of the stock tote, chooses a suction grasp, runs the
 * taught program around it with the 1 kHz arm loop, and climbs the fallback ladder when a grasp misses:
 *   L1 best grasp; L2 next candidate on another patch (at most 2 more tries); L3 NEED_HELP: a person clicks
 *   a point on the camera frame (HELP_ANSWER), 20 s timeout; L4 DONE_FAIL with layer 4 -> the brain sends the
 *   tote to the manual station (TO_MANUAL). Every pick reports which layer finished it.
 * The cell never reads item truth: it gets frames and held/missed from the world (world/PROTOCOL.md).
 *
 * Threads: messaging (brain exchange, 10 Hz idle / at once on a state change), worker (the pick and the ladder),
 * the arm loop (1 kHz, SCHED_FIFO, never blocks on I/O), joints telemetry (30 Hz while moving).
 */
#include "../../common/verra.h"
#include "arm.h"
#include "servo_out.h"
#include "grasp.h"
#include "ipc.h"
#include "net.h"
#include "skill_ipc.h"
#include <math.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>
#include <unistd.h>

/* ---------------------------------------------------------------- options and the taught program */
#ifdef __QNXNTO__
#define TARGET "qnx"
#else
#define TARGET "linux"
#endif
static int LOOP_HZ = 1000, LOOP_TEST = 0, SKILL_PERIOD = 500; static const char *LOOP_CSV = NULL, *SKILL_LOAD = NULL;
static int sl_calls, sl_late, sl_err, sl_ok;
static int WATCH = 1;
static float NET_SKIP = 0.10f;   /* net arm: below this predicted hold, suction is not tried (VERRA_NET_SKIP) */ static uint64_t last_watch;
static int METHOD_EXT = 0, SUCTION_ONLY = 0; static char EXT_NAME[40]; static vsk_cli_t EXT;
static long POLL_NS = 100000000L;   /* status exchange with the brain when nothing changed: 100 ms; VERRA_POLL_MS (fast shifts: 1-2) */
static const char *SERVO_OUT;   /* --servo-out [dry]: PCA9685 output of the six joints, NOT TESTED ON HARDWARE */
static int CELL = 0, METHOD_NET = 0, METHOD_R2 = 0, MOTION = ARM_RT, HELP = 0, PRIO = 50, QUIET = 0;  /* HELP = human_assist, off by default (v1.5) */
static double SPEED = 1;
static v3 HOME = {0.000, -0.550, 0.850}, VIA[8], TOTE0 = {0.255, -0.760, 0.320}, TOOLDOCK = {0.000, -0.450, 0.500};   /* v2.2 */
static double TOOLSWAP_S = 2.5;
static int NVIA = 1, COLS = 3;
static double PITCH = 0.12, APP = 0.20, DROPH = 0.015, VMAX = 1.8, FLOORZ = 0.320, BINTOP = 0.520, TOTETOP = 0.520;

static void load_program(const char *path)
{
    VIA[0] = (v3){0.000, -0.650, 0.800};
    if (!path) return;
    FILE *pf = fopen(path, "r"); char line[256];
    if (!pf) { fprintf(stderr, "vr_cell: no program %s, using the built-in one\n", path); return; }
    NVIA = 0;
    while (fgets(line, sizeof line, pf)) {
        v3 p; char k[32];
        if (sscanf(line, "%31s %lf %lf %lf", k, &p.x, &p.y, &p.z) < 2 || k[0] == '#') continue;
        if (!strcmp(k, "HOME")) HOME = p;
        else if (!strcmp(k, "VIA") && NVIA < 8) VIA[NVIA++] = p;
        else if (!strcmp(k, "TOTE")) TOTE0 = p;
        else if (!strcmp(k, "COLS")) COLS = (int)p.x;
        else if (!strcmp(k, "PITCH")) PITCH = p.x;
        else if (!strcmp(k, "APPROACH")) APP = p.x;
        else if (!strcmp(k, "DROP")) DROPH = p.x;
        else if (!strcmp(k, "VMAX")) VMAX = p.x;
        else if (!strcmp(k, "FLOOR")) FLOORZ = p.x;
        else if (!strcmp(k, "BINTOP")) BINTOP = p.x;
        else if (!strcmp(k, "TOTETOP")) TOTETOP = p.x;
        else if (!strcmp(k, "TOOLDOCK")) TOOLDOCK = p;
        else if (!strcmp(k, "TOOLSWAP")) TOOLSWAP_S = p.x;
    }
    fclose(pf);
}

/* ---------------------------------------------------------------- shared state */
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv_job = PTHREAD_COND_INITIALIZER, cv_dirty = PTHREAD_COND_INITIALIZER;
static vr_cell_status_t st;
static int dirty;
static int job_ready; static vr_cell_cmd_t job;
static int help_ready; static float help_x, help_y;
static int manual_flag, quit_flag;

static void set_state(int state, int layer)
{
    pthread_mutex_lock(&mu);
    st.state = state; if (layer) st.layer = layer; dirty = 1;
    pthread_cond_signal(&cv_dirty);
    pthread_mutex_unlock(&mu);
}

/* trace: one plain sentence per decision, written where the decision is made (v1.8 focus view).
 * region = the name of the @region block (in cell/src) whose code made it. Never called from the 1 kHz loop. */
#include <stdarg.h>
static int cur_task, trace_tote, try_s, try_f, cur_nudged, cur_force; static char cur_name[48] = "item";
static const char *nth(int k) { static const char *w[] = {"first", "second", "third", "fourth", "fifth", "sixth"}; return k >= 1 && k <= 6 ? w[k - 1] : "next"; }
static void trace(const char *ev, const char *region, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void trace(const char *ev, const char *region, const char *fmt, ...)
{
    char why[160]; va_list ap; va_start(ap, fmt); vsnprintf(why, sizeof why, fmt, ap); va_end(ap);
    why[119] = 0;
    for (char *p = why; *p; p++) if (*p == '"' || *p == '\\') *p = '\'';
    tele_send("trace", "\"cell\":%d,\"task\":%d,\"tote\":%d,\"layer\":%d,\"ev\":\"%s\",\"region\":\"%s\",\"why\":\"%s\"", CELL, cur_task, trace_tote, st.layer, ev, region, why);
}

/* the world writes every frame the cell plans on into the run folder (frames/<name>.f32), named in `cell vision` "frame"
 * so the page shows what the arm's camera really got. Default on (Dec 13; ~107 KB a frame, ~340 MB/hour for the 8-cell
 * floor at its measured 3200 vision events/hour); VERRA_SAVE_FRAMES=0 turns it off (dev loops do). */
static int SAVE_FAIL;   /* VERRA_SAVE_FRAMES=fail (fast shifts): only failed lines' frames, with the tote state, via MARK/SAVEFAIL */
static int SAVE_FRAMES = 1; static char last_frame[96] = "";
static void save_frame(void);

/* ---------------------------------------------------------------- the pick */
static world_t W;
static void save_frame(void)
{
    if (!SAVE_FRAMES) return;
    last_frame[0] = 0;
    if (world_req(&W, "SAVE %d t%d", CELL, cur_task) == 0) sscanf(W.line, "SAVED %95s", last_frame);
}
static gr_frame_t F;
static double lift_z(float gz);
/* a grasp point is usable only if the arm reaches it AND the approach point above it (v2.2: every joint limit) */
static int reach_ok(float x, float y, float z) { double q[4]; float zt = gr_cup_z(&F, x, y); if (zt < z) zt = z;
    return arm_ik((v3){x, y, z}, q) == 0 && arm_ik((v3){x, y, lift_z(zt)}, q) == 0; }
static float *scratchf; static void *scratch; static float feat[GR_NFEAT];
static gr_cand_t cand[GR_MAX_CAND];
static uint32_t help_seq;

typedef struct { float x, y, z, score; double ms; const char *method; int tool; float yaw, open, ztop, speed, dwell; } choice_t;
static char last_cands[400] = "[]";   /* top candidates of the last choice, JSON, for `cell vision` */
enum { T_SUCTION = 0, T_FINGERS = 1, T_TOOL3 = 2 };
static int cur_tool = T_SUCTION;
/* ---- v1.1 (Dec 14): a pick program may ship its own tool, <program>.tool.json, hung in rack slot 3 (see verra_skill.h).
 * The cell reads it when it first plans with that program, checks every number against hard ranges (refuses with a
 * reason), tells the simulated world the tool's numbers, and sends them to the program with each request. */
static vs_tool3_t TOOL3; static int tool3_ok; static char tool3_for[40];
static const char *tool_name(int t) { return t == T_FINGERS ? "fingers" : t == T_TOOL3 ? (TOOL3.name[0] ? TOOL3.name : "tool3") : "suction"; }
static int tool3_fam(void) { return tool3_ok ? TOOL3.family : VS_FAM_NONE; }
static int jnum_(const char *j, const char *k, double *v)
{
    char key[48]; snprintf(key, sizeof key, "\"%s\"", k); const char *p = strstr(j, key);
    if (!p) return 0;
    p = strchr(p + strlen(key), ':');
    if (!p) return 0;
    char *e; double d = strtod(p + 1, &e); if (e == p + 1) return 0; *v = d; return 1;
}
static int jstr_(const char *j, const char *k, char *out, size_t n)
{
    char key[48]; snprintf(key, sizeof key, "\"%s\"", k); const char *p = strstr(j, key);
    if (!p) return 0;
    p = strchr(p + strlen(key), ':');
    if (!p) return 0;
    p = strchr(p, '"');
    if (!p) return 0;
    p++;
    size_t i = 0; while (*p && *p != '"' && i + 1 < n) { char ch = *p++; out[i++] = (isalnum((unsigned char)ch) || ch == '_' || ch == '-') ? ch : '_'; }
    out[i] = 0; return i > 0;
}

static int too_close(float x, float y, const float (*tried)[2], int nt)
{
    for (int i = 0; i < nt; i++) if (hypotf(x - tried[i][0], y - tried[i][1]) < 0.030f) return 1;
    return 0;
}

static int cmp_score(const void *a, const void *b)
{
    float d = ((const gr_cand_t *)b)->score - ((const gr_cand_t *)a)->score; return (d > 0) - (d < 0);
}

/* frame + choice of the next grasp not near an earlier try. 1 found, 0 none, -1 world down */
/*@region vision.choose*/
static int choose(int tote, const float (*tried)[2], int nt, choice_t *c)
{
    if (world_frame(&W, CELL, tote, &F) < 0) return -1;
    save_frame();
    if (!scratchf) { scratchf = malloc(sizeof(float) * (size_t)F.w * F.h); scratch = malloc((size_t)gr_rule_scratch_bytes(F.w, F.h)); }
    uint64_t t0 = vr_now_ns();
    gr_frame_fill(&F, scratchf);
    int n;
    if (METHOD_NET) {
        n = gr_net_cands(&F, 3, cand, GR_MAX_CAND, scratch);
        gr_net_score(&F, cand, n, feat);
        qsort(cand, (size_t)n, sizeof cand[0], cmp_score);
    } else if (METHOD_EXT) {
        /* research A/B only: an external proposer (e.g. the GQ-CNN-style network) ranks suction points on this frame */
        static vsk_req_t rq; static vsk_rep_t rp;
        memset(&rq, 0, sizeof rq);
        rq.magic = VSK_MAGIC; rq.sku = (tote - 1000) % VR_SKUS; rq.w = F.w; rq.h = F.h; rq.x0 = F.x0; rq.y0 = F.y0; rq.res = F.res;
        rq.zfloor = F.zfloor; rq.zwall = (float)BINTOP; rq.tx0 = F.x0; rq.ty0 = F.y0; rq.tx1 = F.x0 + F.w * F.res; rq.ty1 = F.y0 + F.h * F.res;
        n = 0;
        if (vsk_cli_call(&EXT, &rq, F.z, &rp, 5000) == 1 && rp.magic == VSK_MAGIC && rp.plan.n > 0 && rp.plan.n <= VS_MAX_ATTEMPTS)
            for (int q = 0; q < rp.plan.n; q++) {
                vr_attempt_t *a = &rp.plan.a[q];
                if (!isfinite(a->x) || !isfinite(a->y) || !isfinite(a->z)) continue;
                cand[n].x = a->x; cand[n].y = a->y; cand[n].z = a->z; cand[n].score = 1.f - 0.01f * q;
                cand[n].px = (int)((a->x - F.x0) / F.res); cand[n].py = (int)((a->y - F.y0) / F.res); cand[n].patch = q; n++;
            }
    } else if (METHOD_R2) {
        n = gr_rule2(&F, cand, 16, scratch);      /* rule2 order: best surface first */
    } else {
        n = gr_rule(&F, cand, 16, scratch);       /* already in rule order: highest patch first */
    }
    double ms = (vr_now_ns() - t0) / 1e6;
    { int o = 0; o += snprintf(last_cands + o, sizeof last_cands - o, "[");
      for (int q = 0; q < n && q < 8; q++) o += snprintf(last_cands + o, sizeof last_cands - o, "%s[%.3f,%.3f,%.3f]", q ? "," : "", cand[q].x, cand[q].y, cand[q].score);
      snprintf(last_cands + o, sizeof last_cands - o, "]"); }
    const char *rg = METHOD_NET ? "vision.net" : METHOD_R2 ? "vision.rule2" : METHOD_EXT ? "vision.ext" : "vision.rule";
    if (n == 0) trace("candidates", rg, "no spot in the tote is flat enough for the suction cup");
    else if (METHOD_NET) trace("candidates", rg, "the net scored %d spots in %.0f ms; it rates the best one %.0f%% to hold", n, ms, 100 * cand[0].score);
    else trace("candidates", rg, "found %d flat surfaces big enough for the suction cup in %.0f ms", n, ms);
    for (int k = 0; k < n; k++) {
        if (too_close(cand[k].x, cand[k].y, tried, nt)) continue;
        if (!reach_ok(cand[k].x, cand[k].y, cand[k].z)) continue;
        if (METHOD_NET && cand[k].score < NET_SKIP && cur_force != 1) {   /* operator forced suction: try it anyway */
            trace("skip", rg, "the net expects suction to fail on the %s (best %.0f%%) - skipping to the next step", cur_name, 100 * cand[k].score);
            return 0;
        }
        if (k > 0) trace("chosen", rg, "aiming at another spot - the better ones were tried already or out of reach");
        else if (METHOD_NET) trace("chosen", rg, "aiming the suction cup at the best-rated spot on the %s", cur_name);
        else trace("chosen", rg, "aiming the suction cup at the middle of the %s surface", METHOD_R2 ? "biggest flat" : "highest flat");
        c->x = cand[k].x; c->y = cand[k].y; c->z = cand[k].z; c->score = cand[k].score; c->ms = ms;
        c->method = METHOD_NET ? "net" : METHOD_R2 ? "rule2" : METHOD_EXT ? EXT_NAME : "rule";
        c->tool = T_SUCTION; c->yaw = 0; c->open = 0; c->ztop = c->z;
        return 1;
    }
    return 0;
}

/*@end*/

static double lift_z(float gz) { double hgt = gz - FLOORZ; return fmax(gz + APP, BINTOP + hgt + 0.04); }

/* finger candidates on a fresh frame, first one not near an earlier try. 1 found, 0 none, -1 world down */
/*@region vision.choose_fingers*/
static gr_fcand_t fcand[64];
static int choose_fingers(int tote, const float (*tried)[2], int nt, choice_t *c)
{
    if (world_frame(&W, CELL, tote, &F) < 0) return -1;
    save_frame();
    if (!scratchf) { scratchf = malloc(sizeof(float) * (size_t)F.w * F.h); scratch = malloc((size_t)gr_rule_scratch_bytes(F.w, F.h)); }
    uint64_t t0 = vr_now_ns();
    gr_frame_fill(&F, scratchf);
    int n = gr_fingers(&F, fcand, 64);
    double ms = (vr_now_ns() - t0) / 1e6;
    { int o = 0; o += snprintf(last_cands + o, sizeof last_cands - o, "[");
      for (int q = 0; q < n && q < 8; q++) o += snprintf(last_cands + o, sizeof last_cands - o, "%s[%.3f,%.3f,%.3f]", q ? "," : "", fcand[q].x, fcand[q].y, fcand[q].score);
      snprintf(last_cands + o, sizeof last_cands - o, "]"); }
    if (n) trace("candidates", "vision.fingers", "found %d places where both fingers fit around a %s", n, cur_name);
    else trace("candidates", "vision.fingers", "the fingers fit nowhere around the %ss", cur_name);
    for (int k = 0; k < n; k++) {
        if (too_close(fcand[k].x, fcand[k].y, tried, nt)) continue;
        if (!reach_ok(fcand[k].x, fcand[k].y, fcand[k].z)) continue;
        c->x = fcand[k].x; c->y = fcand[k].y; c->z = fcand[k].z; c->yaw = fcand[k].yaw; c->open = fcand[k].open;
        c->ztop = gr_cup_z(&F, c->x, c->y); c->score = fcand[k].score; c->ms = ms; c->method = "rule"; c->tool = T_FINGERS;   /* the hand-written finger-pair generator; tool says fingers */
        trace("chosen", "vision.fingers", "opening the fingers %.0f mm to grip across the %s", 1000 * c->open, cur_name);
        return 1;
    }
    return 0;
}

/*@end*/

/*@region tool_change*/
/* tool change at the dock: above, down, swap, up (v1.5 L3) */
static int tool_change(int to, int task)
{
    if (cur_tool == to) return 0;
    static seg_t p[4]; int n = 0; v3 cur = arm_pos();
    v3 dock = TOOLDOCK; if (to == T_TOOL3 || cur_tool == T_TOOL3) dock.x += 0.15;   /* slot 3 sits 0.15 m beside slots 1-2 */
    v3 above = {dock.x, dock.y, dock.z + 0.15};
    p[n++] = (seg_t){above, arm_movetime(cur, above, VMAX), 0, 0, "to_dock"};
    p[n++] = (seg_t){dock, arm_movetime(above, dock, 0.4), TOOLSWAP_S, 0, "tool_swap"};
    p[n++] = (seg_t){above, arm_movetime(dock, above, 0.4), 0, 0, "from_dock"};
    if (arm_run(p, n) < 0) return -1;
    cur_tool = to;
    if (to == T_TOOL3) trace("tool", "tool_change", "changing to the program's own tool %s (rack slot 3)", tool_name(to));
    else trace("tool", "tool_change", to == T_FINGERS ? "changing to the finger gripper at the tool rack" : "changing back to the suction cup at the tool rack");
    tele_send("tool", "\"cell\":%d,\"task\":%d,\"tool\":\"%s\",\"rack\":[%.3f,%.3f,%.3f],\"swap_s\":%.1f", CELL, task, tool_name(to), dock.x, dock.y, dock.z, TOOLSWAP_S);
    return 0;
}

/*@end*/

/*@region motion*/
/* touch: approach above the grasp, go down, vacuum on / close the fingers, settle */
static int move_touch(const choice_t *c)
{
    static seg_t p[4]; int n = 0; v3 cur = arm_pos();
    int fing = c->tool == T_FINGERS || (c->tool == T_TOOL3 && tool3_fam() == VS_FAM_FINGERS);
    arm_set_tool(fing || c->tool == T_TOOL3 ? c->yaw : 0, fing ? c->open + 0.02 : 0);   /* wrist roll + gripper */
    v3 a = {c->x, c->y, lift_z(c->ztop)}, g = {c->x, c->y, c->z};
    p[n++] = (seg_t){a, arm_movetime(cur, a, VMAX), 0, 0, "approach"};
    double sp = c->speed > 0 ? c->speed : 0.5, dw = c->dwell > 0 ? c->dwell : (c->tool == T_FINGERS ? 0.35 : 0.18);
    p[n++] = (seg_t){g, arm_movetime(a, g, sp), dw, 1, "grasp"};
    return arm_run(p, n);
}

static int move_lift(const choice_t *c, int grip)
{
    static seg_t p[2]; v3 cur = arm_pos(), a = {c->x, c->y, lift_z(c->ztop)};
    p[0] = (seg_t){a, arm_movetime(cur, a, 0.6), 0, grip, grip ? "lift" : "retreat"};
    return arm_run(p, 1);
}

/* carry to the order tote slot, release, back home. The PLACE request goes to the world at release. */
static int move_place(const choice_t *c, int slot, int order_tote, int *placed_item)
{
    static seg_t p[24]; int n = 0; v3 cur = arm_pos();
    double hgt = c->ztop - FLOORZ;
    v3 place = { TOTE0.x + (slot % COLS) * PITCH, TOTE0.y + (slot / COLS) * PITCH, TOTE0.z + hgt + DROPH };
    double overz = fmax(place.z + 0.08, TOTETOP + hgt + 0.04);
#define GO(P,V,DW,GR,TAG) do { v3 _p = (P); p[n] = (seg_t){_p, arm_movetime(cur,_p,(V)), DW, GR, TAG}; n++; cur = _p; } while (0)
    for (int i = 0; i < NVIA; i++) GO(VIA[i], VMAX, 0, 1, "via");
    GO(((v3){place.x, place.y, overz}), VMAX, 0, 1, "over_tote");
    GO(place, 0.5, 0.12, 1, "release");
    if (arm_run(p, n) < 0) return -1;
    world_req(&W, "PLACE %d %d %d", CELL, order_tote, slot);
    sscanf(W.line, "PLACED %d", placed_item);
    n = 0; cur = arm_pos();
    GO(((v3){place.x, place.y, overz}), 0.6, 0, 0, "clear");
    for (int i = NVIA - 1; i >= 0; i--) GO(VIA[i], VMAX, 0, 0, "via");
    GO(HOME, VMAX, 0, 0, "home");
    return arm_run(p, n);
#undef GO
}

/*@end*/

/*@region grasp_try*/
/* one grasp try with the tool in c (changes tool if needed): 1 held (item in *item), 0 missed, -1 trouble */
static int try_grasp(const choice_t *c, int tote, int task, int layer, int *item)
{
    if (tool_change(c->tool, task) < 0) return -1;
    tele_send("vision", "\"cell\":%d,\"task\":%d,\"method\":\"%s\",\"tool\":\"%s\",\"x\":%.4f,\"y\":%.4f,\"z\":%.4f,\"yaw\":%.3f,\"open\":%.4f,\"score\":%.4f,\"ms\":%.3f,\"layer\":%d,\"frame\":\"%s\",\"w\":%d,\"h\":%d,\"x0\":%.4f,\"y0\":%.4f,\"res\":%.4f,\"zfloor\":%.4f,\"cand\":%s",
              CELL, task, c->method, tool_name(c->tool), c->x, c->y, c->z, c->yaw, c->open, c->score, c->ms, layer, last_frame,
              F.w, F.h, F.x0, F.y0, F.res, F.zfloor,
              c->method[0] == 's' || c->method[0] == 'c' ? "[]" : last_cands);
    pthread_mutex_lock(&mu);
    st.gx = c->x; st.gy = c->y; st.gz = c->z; st.layer = layer; dirty = 1; pthread_cond_signal(&cv_dirty);
    pthread_mutex_unlock(&mu);
    if (move_touch(c) < 0) return -1;
    int r = c->tool == T_TOOL3
        ? world_req(&W, "GRASP3 %d %d %.4f %.4f %.4f %.4f %.4f %d", CELL, tote, c->x, c->y, c->z, c->yaw, c->open, task)
        : c->tool == T_FINGERS
        ? world_req(&W, "FGRASP %d %d %.4f %.4f %.4f %.4f %.4f %d", CELL, tote, c->x, c->y, c->z, c->yaw, c->open, task)
        : world_req(&W, "GRASP %d %d %.4f %.4f %.4f %d", CELL, tote, c->x, c->y, c->z, task);
    if (r < 0) { trace("trouble", "grasp_try", "lost contact with the simulated world - giving up this line"); return -1; }
    int tno = c->tool == T_FINGERS ? ++try_f : ++try_s;
    const char *tn = c->tool == T_FINGERS ? "finger" : c->tool == T_TOOL3 ? tool_name(T_TOOL3) : "suction";
    if (sscanf(W.line, "HELD %d", item) == 1) {
        if (cur_nudged) trace("held", "grasp_try", "after stirring the tote, the %s %s held", c->tool == T_FINGERS ? "finger gripper" : "suction cup", cur_name);
        else trace("held", "grasp_try", "%s %s try held the %s", nth(tno), tn, cur_name);
        move_lift(c, 1); return 1;
    }
    trace("missed", "grasp_try", "%s %s try missed the %s", nth(tno), tn, cur_name);
    move_lift(c, 0);
    return 0;
}
/*@end*/

/*@region nudge*/
/* L4: stir the tote with the tool around its highest pile, then the world re-settles (new frame follows) */
static int nudge_by_skill;   /* 1: the skill asked to prod before its next try (trace words differ) */
static int do_nudge(int tote, int task)
{
    if (world_frame(&W, CELL, tote, &F) < 0) return -1;
    gr_frame_fill(&F, scratchf);
    int bk = 0; for (int k = 1; k < F.w * F.h; k++) if (F.z[k] > F.z[bk]) bk = k;
    float x = F.x0 + (bk % F.w + 0.5f) * F.res, y = F.y0 + (bk / F.w + 0.5f) * F.res, zt = F.z[bk];
    /* keep the two sweep strokes (+-60 mm, +-30 mm) inside the tote (v2.2: the swing rule refuses paths outside it) */
    float xl = F.x0 + 0.07f, xh = F.x0 + F.w * F.res - 0.07f, yl = F.y0 + 0.04f, yh = F.y0 + F.h * F.res - 0.04f;
    x = x < xl ? xl : x > xh ? xh : x; y = y < yl ? yl : y > yh ? yh : y;
    static seg_t p[6]; int n = 0; v3 cur = arm_pos();
    v3 a = {x, y, lift_z(zt)}, d = {x, y, fmax(zt - 0.015, FLOORZ + 0.02)};
    v3 s1 = {x + 0.06, y + 0.03, d.z}, s2 = {x - 0.06, y - 0.03, d.z};
    p[n++] = (seg_t){a, arm_movetime(cur, a, VMAX), 0, 0, "nudge_approach"};
    p[n++] = (seg_t){d, arm_movetime(a, d, 0.4), 0, 0, "nudge_down"};
    p[n++] = (seg_t){s1, arm_movetime(d, s1, 0.3), 0, 0, "nudge_sweep"};
    p[n++] = (seg_t){s2, arm_movetime(s1, s2, 0.3), 0, 0, "nudge_sweep"};
    p[n++] = (seg_t){a, arm_movetime(s2, a, 0.6), 0, 0, "nudge_up"};
    for (int i = 0; i < n; i++) { double q[4]; if (arm_ik(p[i].p, q)) { trace("nudge", "nudge", "the top of the pile is out of reach - no stirring"); return 0; } }
    if (arm_check(p, n)) { trace("nudge", "nudge", "no safe path for stirring here - no stirring"); return 0; }
    if (arm_run(p, 2) < 0) return -1;
    world_req(&W, "NUDGE %d %d %.4f %.4f %d", CELL, tote, x, y, task);
    if (arm_run(p + 2, 3) < 0) return -1;
    tele_send("nudge", "\"cell\":%d,\"task\":%d,\"x\":%.4f,\"y\":%.4f", CELL, task, x, y);
    if (nudge_by_skill) trace("nudge", "nudge", "prodding the tote before the next try: the arm sweeps through the %ss, then looks again", cur_name);
    else trace("nudge", "nudge", "nothing held - stirring the tote to loosen the %ss, then looking again", cur_name);
    return 1;
}
/*@end*/

/*@region report*/
static int cur_tote; static const char *cur_used = "suction"; static const char *cur_skill = "builtin";
static long reach_lost_now(void) { long c, l; arm_reach_stats(&c, &l); return l; }
static void finish(int task, int ok, int layer, int item, int tries, uint64_t t0)
{
    if (SAVE_FAIL && !ok) world_req(&W, "SAVEFAIL %d %d", CELL, task);
    uint64_t ticks, missed; double p50, p99, mx;
    arm_loop_stats(&ticks, &p50, &p99, &mx, &missed);
    tele_send("pick", "\"cell\":%d,\"tote\":%d,\"sku\":%d,\"task\":%d,\"ok\":%s,\"layer\":%d,\"item\":%d,\"tries\":%d,\"ms\":%.1f,\"method\":\"%s\",\"tool\":\"%s\",\"nudged\":%d,\"exception\":%s,\"skill\":\"%s\",\"motion\":\"%s\",\"target\":\"%s\",\"model_ms\":%.0f,\"reach_lost\":%ld,\"run_fail\":%ld,\"swing_viol\":%ld,\"arm\":\"%s\"",
              CELL, cur_tote, ((cur_tote - 1000) % VR_SKUS + VR_SKUS) % VR_SKUS, task, ok ? "true" : "false", layer, item, tries, (vr_now_ns() - t0) / 1e6, METHOD_NET ? "net" : METHOD_R2 ? "rule2" : METHOD_EXT ? EXT_NAME : "rule",
              cur_used, cur_nudged, ok ? "false" : "true", cur_skill, MOTION == ARM_RT ? "rt" : MOTION == ARM_FAST ? "fast" : "none", TARGET,
              MOTION == ARM_NONE ? 1000 * arm_model_s() : -1.0, reach_lost_now(), arm_run_fails(), arm_swing_violations(), arm_is_baby() ? "baby_x6.25" : "v1");
    if (MOTION != ARM_NONE)
    { double qd[3]; arm_joint_rates(qd);
        tele_send("loop", "\"cell\":%d,\"task\":%d,\"ticks\":%llu,\"late_us_p50\":%.0f,\"late_us_p99\":%.0f,\"late_us_max\":%.0f,\"missed\":%llu,\"rt\":\"%s\",\"prio\":%d,\"qdot_max\":[%.2f,%.2f,%.2f],\"qdot_limit\":3.0,\"speed\":%.1f,\"loop_hz\":%d",
                  CELL, task, (unsigned long long)ticks, p50, p99, mx, (unsigned long long)missed, arm_rt_ok() ? "SCHED_FIFO" : "normal", arm_rt_ok() ? PRIO : 0, qd[0], qd[1], qd[2], SPEED, LOOP_HZ); }
    if (ok) trace("done", "ladder", "the %s is in the order tote", cur_name);
    else trace("exception", "ladder", "could not pick the %s after %d tries: to the problem shelf", cur_name, tries);
    if (!QUIET) printf("PICK cell=%d task=%d ok=%d layer=%d tool=%s tries=%d item=%d\n", CELL, task, ok, layer, cur_used, tries, item);
    set_state(ok ? VR_C_DONE_OK : VR_C_DONE_FAIL, layer);
}

/*@end*/

/*@region help*/
/* human_assist (opt-in): ask a person (or the scripted operator) for a point; 1 held, 0 not, -1 trouble */
static int ask_help(const vr_cell_cmd_t *j, int *item, int *tries)
{
    if (world_frame(&W, CELL, j->stock_tote, &F) < 0 || world_req(&W, "SAVE %d help", CELL) < 0) return -1;
    char name[128] = ""; sscanf(W.line, "SAVED %127s", name);
    gr_frame_fill(&F, scratchf);
    uint32_t req = (uint32_t)CELL * 1000000u + (++help_seq);
    float zmax = F.zfloor; for (int k = 0; k < F.w * F.h; k++) if (F.z[k] > zmax) zmax = F.z[k];
    tele_send("help", "\"cell\":%d,\"req\":%u,\"task\":%d,\"frame\":\"%s\",\"w\":%d,\"h\":%d,\"x0\":%.4f,\"y0\":%.4f,\"res\":%.4f,\"zfloor\":%.4f,\"zmax\":%.4f",
              CELL, req, j->task, name, F.w, F.h, F.x0, F.y0, F.res, F.zfloor, zmax);
    pthread_mutex_lock(&mu);
    help_ready = 0; manual_flag = 0; st.help_req = (int32_t)req; st.state = VR_C_NEED_HELP; st.layer = 4; dirty = 1;
    pthread_cond_signal(&cv_dirty);
    struct timespec dl; clock_gettime(CLOCK_REALTIME, &dl); dl.tv_sec += VR_HELP_TIMEOUT_S;
    while (!help_ready && !manual_flag && !quit_flag)
        if (pthread_cond_timedwait(&cv_job, &mu, &dl)) break;
    int got = help_ready; float hx = help_x, hy = help_y; int man = manual_flag;
    help_ready = 0; st.help_req = 0; st.state = VR_C_BUSY; dirty = 1; pthread_cond_signal(&cv_dirty);
    pthread_mutex_unlock(&mu);
    if (!got) { tele_send("help", "\"cell\":%d,\"req\":%u,\"task\":%d,\"resolved\":\"%s\"", CELL, req, j->task, man ? "manual" : "timeout"); return 0; }
    tele_send("help", "\"cell\":%d,\"req\":%u,\"task\":%d,\"resolved\":\"answered\",\"x\":%.4f,\"y\":%.4f", CELL, req, j->task, hx, hy);
    choice_t c = {0};
    c.x = hx; c.y = hy; c.z = c.ztop = gr_cup_z(&F, hx, hy); c.method = "click"; c.tool = T_SUCTION;  /* never called "human": the cell cannot tell */
    double q[4];
    if (arm_ik((v3){c.x, c.y, c.z}, q)) return 0;
    (*tries)++;
    int g = try_grasp(&c, j->stock_tote, j->task, 4, item);
    if (g == 1) { move_place(&c, j->slot, j->order_tote, item); cur_used = "suction"; }
    return g;
}

/*@end*/

/*@region skill.fence*/
/* ------------------------------------------------------------------ skills and the fence (v1.6)
 * A skill (one kind's pick program, maybe written by the engineer agent) runs in its own vr_skill process. The cell
 * asks it for a plan, waits at most SKILL_WAIT_MS, and treats the answer as untrusted: every attempt is checked
 * (tool, finite numbers, inside the tote, z range, reach, opening) and dropped if wrong; speed, press and dwell are
 * clamped. A late, crashed, garbage or partly-wrong answer is a strike; SKILL_MAX_STRIKES in a row unloads the skill
 * (rollback) and the built-in chooser carries on. The 1 kHz arm loop never sees any of this. */
#define SKILL_WAIT_MS 50
#define SKILL_MAX_STRIKES 3
typedef struct { char name[40]; int on, strikes, bad, nlog, from_env; vsk_cli_t cli; vr_log_t log[VS_LOG_N]; } skill_t;
static skill_t SK_OFF;   /* "no skill" */
static skill_t SK[VR_SKUS];

static void load_skill_map(void)
{
    const char *m = getenv("VERRA_SKILL_MAP");               /* "sku:name,sku:name" until the brain passes it */
    if (!m) return;
    char buf[512]; snprintf(buf, sizeof buf, "%s", m);
    for (char *tok = strtok(buf, ","); tok; tok = strtok(NULL, ",")) {
        int sku; char name[40];
        if (sscanf(tok, "%d:%39s", &sku, name) == 2 && sku >= 0 && sku < VR_SKUS) {
            snprintf(SK[sku].name, sizeof SK[sku].name, "%s", name); SK[sku].on = 1; SK[sku].from_env = 1;
            vsk_cli_open(&SK[sku].cli, name, CELL);
        }
    }
}

/* skills unloaded after 3 strikes: never asked again by this cell, even if the brain names them (it should not) */
static char ROLLED[16][40]; static int NROLLED;
static int ROLLED_ABSENT[16];        /* 1 = switched off only because its runner was not there (every strike "no_answer") */
static double ROLLED_PROBE[16];      /* last time we looked for that runner, seconds */
static int rolled_back(const char *n) { for (int q = 0; q < NROLLED; q++) if (!strcmp(ROLLED[q], n)) return 1; return 0; }
/* Re-arm (Dec 13): a skill switched off only because its runner was missing (e.g. deployed before its binary reached the
 * guest) is switched back on once its runner is up; checked at most every 2 s while the brain keeps naming it.
 * A skill that answered late, wrong or out of range stays off for good on this cell. */
static void skill_rearm_check(const char *n)
{
    for (int q = 0; q < NROLLED; q++) {
        if (strcmp(ROLLED[q], n) || !ROLLED_ABSENT[q]) continue;
        double now = vr_now_ns() / 1e9;
        if (now - ROLLED_PROBE[q] < 2.0) return;
        ROLLED_PROBE[q] = now;
        if (!vsk_runner_up(n)) return;
        for (int r = q; r < NROLLED - 1; r++) { memcpy(ROLLED[r], ROLLED[r + 1], sizeof ROLLED[0]); ROLLED_ABSENT[r] = ROLLED_ABSENT[r + 1]; ROLLED_PROBE[r] = ROLLED_PROBE[r + 1]; }
        NROLLED--;
        for (int k = 0; k < VR_SKUS; k++) if (!strcmp(SK[k].name, n)) { SK[k].strikes = 0; SK[k].bad = 0; SK[k].on = 1; }
        trace("skill_rearm", "skill.fence", "skill %s is running now - switched back on", n);
        tele_send("skill", "\"cell\":%d,\"skill\":\"%s\",\"ev\":\"rearm\",\"why\":\"its runner is up now; it was switched off only for not running\"", CELL, n);
        return;
    }
}

/* v1.9: the brain names the skill per line in vr_cell_cmd_t.skill ("" = built-in, then VERRA_SKILL_MAP applies) */
static skill_t *skill_for_line(int sku, const char *cmdskill)
{
    skill_t *k = &SK[sku];
    char nm[24]; memcpy(nm, cmdskill, 23); nm[23] = 0;
    if (nm[0]) {
        if (strcmp(k->name, nm)) {
            if (k->name[0]) vsk_cli_close(&k->cli);
            memset(k, 0, sizeof *k);       /* the brain's choice replaces an env one for this SKU */
            snprintf(k->name, sizeof k->name, "%s", nm);
            vsk_cli_open(&k->cli, nm, CELL);
            k->on = 1;
        }
        if (rolled_back(nm)) { skill_rearm_check(nm); if (rolled_back(nm)) k->on = 0; }
        return k;
    }
    if (k->from_env && k->name[0] && rolled_back(k->name)) skill_rearm_check(k->name);
    return k->from_env ? k : &SK_OFF;     /* "" = built-in, unless VERRA_SKILL_MAP names one for this SKU */
}

static void skill_log(skill_t *k, const choice_t *c, int held, int layer, float hx, float hy)
{
    memmove(&k->log[1], &k->log[0], sizeof(vr_log_t) * (VS_LOG_N - 1));
    k->log[0] = (vr_log_t){ (uint8_t)c->tool, (uint8_t)held, (uint8_t)layer, 0, c->x - hx, c->y - hy, c->z, c->yaw };
    if (k->nlog < VS_LOG_N) k->nlog++;
}

/* strikes count per skill (by name, across its SKUs), in a row; a clean answer resets them */
static int cur_tote_for_skill;
static void set_strikes(const char *name, int v) { for (int q = 0; q < VR_SKUS; q++) if (!strcmp(SK[q].name, name)) { SK[q].strikes = v; if (!v) SK[q].bad = 0; } }
static void clean_answer(skill_t *k) { set_strikes(k->name, 0); }
static double strike_ms;   /* measured time of the call that struck (50+ for a late one: the wait that ran out) */
static void strike(skill_t *k, int sku, int task, const char *why)
{
    int v = k->strikes + 1; set_strikes(k->name, v);
    if (strcmp(why, "no_answer")) for (int q = 0; q < VR_SKUS; q++) if (!strcmp(SK[q].name, k->name)) SK[q].bad++;   /* answered badly */
    tele_send("skill", "\"cell\":%d,\"task\":%d,\"tote\":%d,\"sku\":%d,\"kind\":\"%s\",\"skill\":\"%s\",\"ev\":\"strike\",\"why\":\"%s\",\"ms\":%.1f,\"budget_ms\":%d,\"strikes\":%d",
              CELL, task, cur_tote_for_skill, sku, cur_name, k->name, why, strike_ms, SKILL_WAIT_MS, v);
    if (v >= SKILL_MAX_STRIKES) {
        for (int q = 0; q < VR_SKUS; q++) if (!strcmp(SK[q].name, k->name)) SK[q].on = 0;
        if (NROLLED < 16) { ROLLED_ABSENT[NROLLED] = (k->bad == 0); ROLLED_PROBE[NROLLED] = 0; snprintf(ROLLED[NROLLED++], sizeof ROLLED[0], "%s", k->name); }
        trace("skill_rollback", "skill.fence", "skill %s failed %d times in a row - switched off, the built-in picker takes over", k->name, v);
        tele_send("skill", "\"cell\":%d,\"task\":%d,\"tote\":%d,\"sku\":%d,\"kind\":\"%s\",\"skill\":\"%s\",\"ev\":\"rollback\",\"name\":\"%s\",\"strikes\":%d,\"why\":\"%d strikes in a row; built-in chooser from now on\"", CELL, task, cur_tote_for_skill, sku, cur_name, k->name, k->name, v, v);
    }
}

/* The skill call runs on a helper thread and the cell waits at most SKILL_WAIT_MS on a condition variable.
 * Why: once a skill process has received a request, the cell cannot rely on cancelling that request from its own
 * side, so a slow skill could hold the cell until it answers. Our test skill that stalls 120 ms showed it. With the
 * helper the cell moves on at 50 ms; the helper stays blocked until the skill answers or its runner dies, and a call
 * made meanwhile is a "busy" strike. */
static pthread_mutex_t sk_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t sk_cv = PTHREAD_COND_INITIALIZER;
static int sk_busy, sk_done, sk_res, sk_go, sk_waiter_gone;
static vsk_cli_t *sk_cli; static const vsk_req_t *sk_rq; static const float *sk_z; static vsk_rep_t sk_rp_buf;
static vsk_req_t sk_rq_copy; static float *sk_z_copy; static size_t sk_z_cap;
static void *skill_helper(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&sk_mu);
    for (;;) {
        while (!sk_go) pthread_cond_wait(&sk_cv, &sk_mu);
        sk_go = 0; vsk_cli_t *c = sk_cli;
        pthread_mutex_unlock(&sk_mu);
        uint64_t t0 = vr_now_ns();
        int r = vsk_cli_call(c, sk_rq, sk_z, &sk_rp_buf, 1000);     /* blocks as long as the skill takes (<= ~200 ms) */
        double ms = (vr_now_ns() - t0) / 1e6;
        pthread_mutex_lock(&sk_mu);
        if (sk_waiter_gone)       /* the cell had already given up: say how long the answer really took (or that it never came) */
            tele_send("skill", "\"cell\":%d,\"skill\":\"%s\",\"ev\":\"late_answer\",\"ms\":%.1f,\"answered\":%s", CELL, c->name, ms, r == 1 ? "true" : "false");
        sk_waiter_gone = 0;
        sk_res = r; sk_done = 1; sk_busy = 0;
        pthread_cond_broadcast(&sk_cv);
    }
    return NULL;
}
/* 1 reply, 0 late, -1 no skill / died, -2 still busy with an earlier late call */
static int skill_call_fenced(vsk_cli_t *c, const vsk_req_t *rq, const float *z, vsk_rep_t *rp, int wait_ms)
{
    static int started; static pthread_t th;
    pthread_mutex_lock(&sk_mu);
    if (!started) { pthread_create(&th, NULL, skill_helper, NULL); started = 1; }
    if (sk_busy) { pthread_mutex_unlock(&sk_mu); return -2; }
    size_t nz = (size_t)rq->w * rq->h;
    if (nz > sk_z_cap) { free(sk_z_copy); sk_z_copy = malloc(sizeof(float) * nz); sk_z_cap = nz; }
    sk_rq_copy = *rq; memcpy(sk_z_copy, z, sizeof(float) * nz);     /* the helper may outlive this call */
    sk_cli = c; sk_rq = &sk_rq_copy; sk_z = sk_z_copy; sk_done = 0; sk_busy = 1; sk_go = 1;
    pthread_cond_broadcast(&sk_cv);
    struct timespec dl; clock_gettime(CLOCK_REALTIME, &dl);
    dl.tv_nsec += (long)wait_ms * 1000000L; while (dl.tv_nsec >= 1000000000L) { dl.tv_nsec -= 1000000000L; dl.tv_sec++; }
    while (!sk_done) if (pthread_cond_timedwait(&sk_cv, &sk_mu, &dl)) break;
    int r = sk_done ? sk_res : 0;
    if (!sk_done) sk_waiter_gone = 1;
    if (sk_done && r == 1) *rp = sk_rp_buf;
    pthread_mutex_unlock(&sk_mu);
    return r;
}

static int finite3(float a, float b, float c) { return isfinite(a) && isfinite(b) && isfinite(c); }

/* ask the skill; fills ch[] with checked attempts. returns n (>0), 0 = use built-in, -1 world trouble */

/* load + fence the program's own tool; returns 1 if a valid tool is armed, 0 if none or refused (why in *why) */
static int tool3_load(const char *prog, char *why, size_t nw)
{
    snprintf(tool3_for, sizeof tool3_for, "%s", prog); tool3_ok = 0; memset(&TOOL3, 0, sizeof TOOL3); vsk_cli_set_tool3(NULL);
    const char *d = getenv("VERRA_TOOL3_DIR"); if (!d || !*d) d = getenv("VERRA_SKILL_DIR"); if (!d || !*d) d = ".";
    char path[256]; snprintf(path, sizeof path, "%s/%s.tool.json", d, prog);
    FILE *f = fopen(path, "r"); if (!f) { snprintf(why, nw, "no tool file"); return 0; }
    char j[2048]; size_t n = fread(j, 1, sizeof j - 1, f); fclose(f); j[n] = 0;
    char fam[16] = ""; jstr_(j, "family", fam, sizeof fam); jstr_(j, "name", TOOL3.name, sizeof TOOL3.name);
    if (!TOOL3.name[0]) snprintf(TOOL3.name, sizeof TOOL3.name, "%.24s_tool", prog);
    double v, mass = -1; jnum_(j, "mass_kg", &mass);
#define NEED(key, lo, hi, dst, scale) do { if (!jnum_(j, key, &v)) { snprintf(why, nw, "%s missing", key); return 0; } \
        if (!(v >= (lo) && v <= (hi))) { snprintf(why, nw, "%s %.4g outside %g..%g", key, v, (double)(lo), (double)(hi)); return 0; } (dst) = (float)(v * (scale)); } while (0)
    if (!(mass >= 0.05 && mass <= 1.5)) { snprintf(why, nw, "mass_kg %.3g outside 0.05..1.5", mass); return 0; }
    TOOL3.mass_kg = (float)mass;
    if (!strcmp(fam, "suction")) {
        TOOL3.family = VS_FAM_SUCTION; float cups = 1; if (jnum_(j, "cups", &v)) cups = (float)v;
        if (cups != 1 && cups != 2) { snprintf(why, nw, "cups %.3g: 1 or 2", cups); return 0; }
        TOOL3.cups = (uint8_t)cups;
        NEED("cup_d_mm", 20, 60, TOOL3.cup_d, 0.001); NEED("bellows_mm", 5, 25, TOOL3.bellows, 0.001);
        if (TOOL3.cups == 2) { NEED("spacing_mm", 40, 150, TOOL3.spacing, 0.001);
            if (TOOL3.spacing < TOOL3.cup_d + 0.005f) { snprintf(why, nw, "spacing %.0f mm too small for two %.0f mm cups", TOOL3.spacing * 1000, TOOL3.cup_d * 1000); return 0; } }
    } else if (!strcmp(fam, "fingers")) {
        TOOL3.family = VS_FAM_FINGERS;
        NEED("finger_len_mm", 40, 160, TOOL3.finger_len, 0.001); NEED("max_open_mm", 30, 180, TOOL3.max_open, 0.001);
        NEED("pad_w_mm", 10, 40, TOOL3.pad_w, 0.001); NEED("grip_n", 10, 80, TOOL3.grip_n, 1.0);
    } else if (!strcmp(fam, "magnet")) {
        TOOL3.family = VS_FAM_MAGNET;
        NEED("face_w_mm", 20, 120, TOOL3.face_w, 0.001); NEED("face_l_mm", 20, 200, TOOL3.face_l, 0.001); NEED("pull_n", 50, 600, TOOL3.pull_n, 1.0);
        if (TOOL3.face_w > TOOL3.face_l) { float t = TOOL3.face_w; TOOL3.face_w = TOOL3.face_l; TOOL3.face_l = t; }
    } else { snprintf(why, nw, "family '%s': suction, fingers or magnet", fam); return 0; }
#undef NEED
    /* tell the simulated world this cell's slot-3 tool */
    if (world_req(&W, "TOOL3 %d %d %d %.4f %.4f %.4f %.4f %.4f %.4f %.2f %.4f %.4f %.2f %.3f", CELL, TOOL3.family, TOOL3.cups, TOOL3.cup_d,
                  TOOL3.spacing, TOOL3.bellows, TOOL3.finger_len, TOOL3.max_open, TOOL3.pad_w, TOOL3.grip_n, TOOL3.face_w, TOOL3.face_l,
                  TOOL3.pull_n, TOOL3.mass_kg) < 0 || strncmp(W.line, "OK", 2)) { snprintf(why, nw, "the world did not accept it (%.60s)", W.line); return 0; }
    tool3_ok = 1; vsk_cli_set_tool3(&TOOL3); why[0] = 0;
    return 1;
}
static void tool3_announce(const char *prog, const char *why)
{
    static const char *fn[] = { "none", "suction", "fingers", "magnet" };
    if (tool3_ok) {
        trace("tool3", "skill.fence", "program %s brings its own tool %s (%s) - checked, hung in rack slot 3", prog, TOOL3.name, fn[TOOL3.family]);
        tele_send("tool3", "\"cell\":%d,\"skill\":\"%s\",\"ok\":true,\"name\":\"%s\",\"family\":\"%s\",\"cups\":%d,\"cup_d_mm\":%.1f,\"spacing_mm\":%.1f,\"bellows_mm\":%.1f,"
                  "\"finger_len_mm\":%.1f,\"max_open_mm\":%.1f,\"pad_w_mm\":%.1f,\"grip_n\":%.1f,\"face_w_mm\":%.1f,\"face_l_mm\":%.1f,\"pull_n\":%.1f,\"mass_kg\":%.3f,\"rack\":[%.3f,%.3f,%.3f]",
                  CELL, prog, TOOL3.name, fn[TOOL3.family], TOOL3.cups, TOOL3.cup_d * 1000, TOOL3.spacing * 1000, TOOL3.bellows * 1000,
                  TOOL3.finger_len * 1000, TOOL3.max_open * 1000, TOOL3.pad_w * 1000, TOOL3.grip_n, TOOL3.face_w * 1000, TOOL3.face_l * 1000,
                  TOOL3.pull_n, TOOL3.mass_kg, TOOLDOCK.x + 0.15, TOOLDOCK.y, TOOLDOCK.z);
    } else if (strcmp(why, "no tool file")) {
        trace("tool3", "skill.fence", "program %s brings a tool the cell refuses: %s", prog, why);
        tele_send("tool3", "\"cell\":%d,\"skill\":\"%s\",\"ok\":false,\"why\":\"%s\"", CELL, prog, why);
    }
}
static int skill_plan_req(skill_t *k, int sku, int tote, int task, int pass, choice_t *ch, int *nudge_first, float *hx, float *hy)
{
    static vsk_req_t rq; static vsk_rep_t rp;
    if (strcmp(tool3_for, k->name)) { char why[120]; tool3_load(k->name, why, sizeof why); tool3_announce(k->name, why); }
    if (world_frame(&W, CELL, tote, &F) < 0) return -1;
    save_frame();
    if (!scratchf) { scratchf = malloc(sizeof(float) * (size_t)F.w * F.h); scratch = malloc((size_t)gr_rule_scratch_bytes(F.w, F.h)); }
    gr_frame_fill(&F, scratchf);
    int bk = 0; for (int q = 1; q < F.w * F.h; q++) if (F.z[q] > F.z[bk]) bk = q;
    *hx = F.x0 + (bk % F.w + 0.5f) * F.res; *hy = F.y0 + (bk / F.w + 0.5f) * F.res;
    memset(&rq, 0, sizeof rq);
    rq.magic = VSK_MAGIC; rq.sku = sku; rq.pass = pass; rq.w = F.w; rq.h = F.h;
    rq.x0 = F.x0; rq.y0 = F.y0; rq.res = F.res; rq.zfloor = F.zfloor; rq.zwall = (float)BINTOP;
    rq.tx0 = F.x0; rq.ty0 = F.y0; rq.tx1 = F.x0 + F.w * F.res; rq.ty1 = F.y0 + F.h * F.res;
    /* the built-in chooser's candidates: suction (as configured) and finger pairs */
    int n = METHOD_NET ? gr_net_cands(&F, 3, cand, GR_MAX_CAND, scratch) : METHOD_R2 ? gr_rule2(&F, cand, 32, scratch) : gr_rule(&F, cand, 32, scratch);
    if (METHOD_NET) { gr_net_score(&F, cand, n, feat); qsort(cand, (size_t)n, sizeof cand[0], cmp_score); }
    int nc = 0;
    for (int q = 0; q < n && nc < 40; q++)
        rq.cand[nc++] = (vr_cand_t){ VS_SUCTION, (uint8_t)(METHOD_NET ? 2 : METHOD_R2 ? 1 : 0), 0, cand[q].x, cand[q].y, cand[q].z, 0, 0, cand[q].score };
    int nf = gr_fingers(&F, fcand, 64);
    for (int q = 0; q < nf && nc < VS_MAX_CANDS; q++)
        rq.cand[nc++] = (vr_cand_t){ VS_FINGERS, 3, 0, fcand[q].x, fcand[q].y, fcand[q].z, fcand[q].yaw, fcand[q].open, fcand[q].score };
    rq.ncand = nc; rq.nlog = k->nlog; memcpy(rq.log, k->log, sizeof rq.log);
    uint64_t t0 = vr_now_ns();
    cur_tote_for_skill = tote;
    int r = skill_call_fenced(&k->cli, &rq, F.z, &rp, SKILL_WAIT_MS);
    double ms = (vr_now_ns() - t0) / 1e6;
    strike_ms = ms;
    trace("skill_ask", "skill.fence", "asking skill %s how to pick the %s", k->name, cur_name);
    if (r == 0) { trace("skill_strike", "skill.fence", "skill %s did not answer within %d ms - using the built-in picker", k->name, SKILL_WAIT_MS); strike(k, sku, task, "late"); return 0; }
    if (r == -2) { trace("skill_strike", "skill.fence", "skill %s is still stuck on an earlier request - using the built-in picker", k->name); strike(k, sku, task, "busy"); return 0; }
    if (r < 0)  { trace("skill_strike", "skill.fence", "skill %s is not running - using the built-in picker", k->name); strike(k, sku, task, "no_answer"); return 0; }
    if (rp.magic != VSK_MAGIC || rp.status < 0 || rp.plan.n < 0 || rp.plan.n > VS_MAX_ATTEMPTS) { strike(k, sku, task, "garbage"); return 0; }
    if (rp.status == 0 || rp.plan.n == 0) { clean_answer(k); return 0; }     /* the skill says: use the built-in */
    int m = 0, bad = 0, clamped = 0; *nudge_first = -1;   /* index (in the kept plan) of the first attempt to prod before */
    for (int q = 0; q < rp.plan.n; q++) {
        vr_attempt_t a = rp.plan.a[q];
        if (a.tool == VS_TOOL3 && !tool3_ok) { bad++; continue; }          /* no valid tool of its own: dropped */
        if (a.tool > VS_TOOL3 || !finite3(a.x, a.y, a.z) || !finite3(a.yaw, a.open, a.approach_speed) || !isfinite(a.press_mm)) { bad++; continue; }
        if (a.x < rq.tx0 || a.x > rq.tx1 || a.y < rq.ty0 || a.y > rq.ty1 || a.z < F.zfloor || a.z > F.zfloor + 0.30f) { bad++; continue; }
        if (a.tool == VS_FINGERS && (a.open < 0.005f || a.open > VS_F_MAXOPEN)) { bad++; continue; }
        int t3f = a.tool == VS_TOOL3 && tool3_fam() == VS_FAM_FINGERS, t3s = a.tool == VS_TOOL3 && !t3f;   /* t3s: suction or magnet: straight down */
        if (t3f && (a.open < 0.005f || a.open > TOOL3.max_open)) { bad++; continue; }
        double qj[4]; if (arm_ik((v3){a.x, a.y, a.z}, qj)) { bad++; continue; }
        float sp = a.approach_speed, pr = a.press_mm; int dw = a.dwell_ms;
        if (sp < VS_SPEED_MIN || sp > VS_SPEED_MAX) { sp = sp < VS_SPEED_MIN ? VS_SPEED_MIN : VS_SPEED_MAX; clamped++; }
        float prmax = (t3s && tool3_fam() == VS_FAM_SUCTION) ? TOOL3.bellows * 1000.f : (t3s ? 2.0f : VS_PRESS_MAX_MM);
        if (pr < 0 || pr > prmax) { pr = pr < 0 ? 0 : prmax; clamped++; }
        if (dw > VS_DWELL_MAX_MS) { dw = VS_DWELL_MAX_MS; clamped++; }
        choice_t *c = &ch[m++];
        memset(c, 0, sizeof *c);
        c->tool = a.tool == VS_TOOL3 ? T_TOOL3 : a.tool == VS_FINGERS ? T_FINGERS : T_SUCTION;
        c->x = a.x; c->y = a.y; c->yaw = a.yaw; c->open = a.open;
        int down = c->tool == T_SUCTION || t3s;
        c->z = down ? a.z - pr / 1000.f : a.z;
        c->ztop = down ? a.z : gr_cup_z(&F, a.x, a.y);
        c->speed = sp; c->dwell = dw > 0 ? dw / 1000.f : 0; c->score = 0; c->ms = ms; c->method = "skill";
        if (a.nudge_first && *nudge_first < 0) *nudge_first = m - 1;
    }
    tele_send("skill", "\"cell\":%d,\"task\":%d,\"sku\":%d,\"skill\":\"%s\",\"ev\":\"plan\",\"pass\":%d,\"n\":%d,\"kept\":%d,\"dropped\":%d,\"clamped\":%d,\"ms\":%.2f,\"skill_ms\":%.2f,\"note\":\"%.60s\"",
              CELL, task, sku, k->name, pass, rp.plan.n, m, bad, clamped, ms, rp.ms, rp.plan.note);
    if (bad) trace("skill_plan", "skill.fence", "skill %s answered in %.1f ms but %d of its moves were outside the safe limits - dropped", k->name, ms, bad);
    else trace("skill_plan", "skill.fence", "skill %s answered in %.1f ms: %.60s", k->name, ms, rp.plan.note[0] ? rp.plan.note : "a plan");
    if (bad) strike(k, sku, task, "out_of_range"); else clean_answer(k);
    return m;
}

/* run a skill for this line: 1 held (placed), 0 the skill's attempts all missed (or it gave none: *used = 0), -1 trouble */
static int run_skill(const vr_cell_cmd_t *j, skill_t *k, int sku, int pass, int *item, int *tries, int *layer, int *used)
{
    choice_t ch[VS_MAX_ATTEMPTS]; int nudge = -1; float hx, hy;
    int n = skill_plan_req(k, sku, j->stock_tote, j->task, pass, ch, &nudge, &hx, &hy);
    *used = n > 0;
    if (n <= 0) return n;
    if (nudge >= 0 && pass == 0) {
        /* contract v1: nudge_first on attempt q = try attempts 0..q-1 as planned, then prod, new frame, re-plan (pass 1).
         * (Before Dec 13 the cell honoured the flag only on attempt 0; a flag on a later attempt was ignored.) */
        for (int q = 0; q < nudge; q++) {
            (*tries)++;
            int g = try_grasp(&ch[q], j->stock_tote, j->task, q == 0 ? 1 : (ch[q].tool == T_FINGERS ? 3 : 2), item);
            if (g < 0) return -1;
            skill_log(k, &ch[q], g == 1, q == 0 ? 1 : 2, hx, hy);
            if (g == 1) { cur_used = tool_name(ch[q].tool); move_place(&ch[q], j->slot, j->order_tote, item); *layer = q == 0 ? 1 : 2; return 1; }
        }
        nudge_by_skill = 1; int nr = do_nudge(j->stock_tote, j->task); nudge_by_skill = 0;
        if (nr < 0) return -1;
        cur_nudged = 1;
        n = skill_plan_req(k, sku, j->stock_tote, j->task, 1, ch, &nudge, &hx, &hy);
        if (n <= 0) { *used = 0; return n; }
        pass = 1;
    }
    for (int q = 0; q < n; q++) {
        int lay = pass ? 4 : (q == 0 ? 1 : (ch[q].tool == T_FINGERS ? 3 : 2));
        (*tries)++;
        int g = try_grasp(&ch[q], j->stock_tote, j->task, lay, item);
        if (g < 0) return -1;
        skill_log(k, &ch[q], g == 1, lay, hx, hy);
        if (g == 1) { cur_used = tool_name(ch[q].tool); move_place(&ch[q], j->slot, j->order_tote, item); *layer = lay; return 1; }
    }
    return 0;
}

/*@end*/

/*@region ladder*/
/* the v1.5 ladder: L1 suction best, L2 suction other patches (max 2), L3 tool change + fingers (max 2),
 * L4 nudge + one more pass (suction then fingers); then human_assist if on; else an exception (DONE_FAIL layer 4) */
static void do_pick(const vr_cell_cmd_t *j)
{
    arm_model_reset();
    if (SAVE_FAIL) world_req(&W, "MARK %d", CELL);
    uint64_t t0 = vr_now_ns(); cur_tote = j->stock_tote; cur_nudged = 0; cur_used = "suction"; cur_skill = "builtin"; cur_task = j->task; trace_tote = j->stock_tote; try_s = try_f = 0;
    float tried[12][2]; int nt = 0, item = -1, tries = 0;
    choice_t c;
    /* per-arm tool choice from the page arrives in cmd.skill as "tool:fingers" | "tool:suction" | "tool:auto"
     * (a skill name never starts with "tool:"): fingers = skip suction; suction = never change to the fingers */
    int force = 0;                                    /* 0 auto, 1 suction only, 2 fingers only */
    cur_force = 0;
    char cmdskill[24]; memcpy(cmdskill, j->skill, 23); cmdskill[23] = 0;
    if (!strncmp(cmdskill, "tool:", 5)) {
        force = !strcmp(cmdskill + 5, "suction") ? 1 : !strcmp(cmdskill + 5, "fingers") ? 2 : 0;
        cmdskill[0] = 0; cur_force = force;
        if (force) trace("tool_choice", "ladder", force == 2 ? "the operator chose the finger gripper for this arm" : "the operator chose the suction cup for this arm");
    }
    int sku = (j->stock_tote - 1000) % VR_SKUS; if (sku < 0) sku += VR_SKUS;      /* CONTRACT v1.4 rule */
    snprintf(cur_name, sizeof cur_name, "item");                                  /* catalogue name, for the captions */
    if (world_req(&W, "NAME %d", sku) == 0 && !strncmp(W.line, "NAME ", 5)) snprintf(cur_name, sizeof cur_name, "%.47s", W.line + 5);
    skill_t *k = force ? &SK_OFF : skill_for_line(sku, cmdskill);   /* a forced tool means the built-in ladder */
    if (k->on) {
        int layer = 1, used = 0;
        int r = run_skill(j, k, sku, 0, &item, &tries, &layer, &used);
        if (used) cur_skill = k->name;
        if (r < 0) { finish(j->task, 0, 4, -1, tries, t0); return; }
        if (r == 1) { finish(j->task, 1, layer, item, tries, t0); return; }
        if (used) {                                   /* the skill's plan missed: L4 nudge, one re-plan, else exception */
            if (!cur_nudged) {
                if (do_nudge(j->stock_tote, j->task) < 0) { finish(j->task, 0, 4, -1, tries, t0); return; }
                cur_nudged = 1;
            }
            if (k->on) {
                r = run_skill(j, k, sku, 1, &item, &tries, &layer, &used);
                if (r == 1) { finish(j->task, 1, 4, item, tries, t0); return; }
                if (used || r < 0) { finish(j->task, 0, 4, -1, tries, t0); return; }
            }
        }
        /* no usable plan: the built-in ladder below does the line */
    }
    for (int pass = 0; pass < 2; pass++) {
        int ns = force == 2 ? 0 : (pass ? 2 : 3), nf = (SUCTION_ONLY || force == 1) ? 0 : (pass ? 1 : (force == 2 ? 3 : 2));
        if (SUCTION_ONLY && pass) break;              /* A/B mode: suction L1/L2 only, like ab3 */
        if (pass) trace("ladder", "ladder", "trying the stirred tote once more: suction first, then the fingers");
        else trace("ladder", "ladder", "next order line: one %s", cur_name);
        for (int a = 0; a < ns; a++) {
            int layer = pass ? 4 : (a == 0 ? 1 : 2);
            int r = choose(j->stock_tote, (const float (*)[2])tried, nt, &c);
            if (r < 0) { finish(j->task, 0, 4, -1, tries, t0); return; }
            if (r == 0) break;
            tries++;
            int g = try_grasp(&c, j->stock_tote, j->task, layer, &item);
            if (g < 0) { finish(j->task, 0, 4, -1, tries, t0); return; }
            if (g == 1) { cur_used = "suction"; move_place(&c, j->slot, j->order_tote, &item); finish(j->task, 1, layer, item, tries, t0); return; }
            if (nt < 12) { tried[nt][0] = c.x; tried[nt][1] = c.y; nt++; }
        }
        if (!pass && !SUCTION_ONLY) {
            if (try_s) trace("ladder", "ladder", "suction did not hold the %s - next, the finger gripper", cur_name);
            else trace("ladder", "ladder", "suction will not hold the %s - next, the finger gripper", cur_name);
        }
        for (int a = 0; a < nf; a++) {
            int layer = pass ? 4 : 3;
            int r = choose_fingers(j->stock_tote, (const float (*)[2])tried, nt, &c);
            if (r < 0) { finish(j->task, 0, 4, -1, tries, t0); return; }
            if (r == 0) break;
            tries++;
            int g = try_grasp(&c, j->stock_tote, j->task, layer, &item);
            if (g < 0) { finish(j->task, 0, 4, -1, tries, t0); return; }
            if (g == 1) { cur_used = "fingers"; move_place(&c, j->slot, j->order_tote, &item); finish(j->task, 1, layer, item, tries, t0); return; }
            if (nt < 12) { tried[nt][0] = c.x; tried[nt][1] = c.y; nt++; }
        }
        if (pass == 0 && !SUCTION_ONLY) {
            int r = do_nudge(j->stock_tote, j->task);
            if (r < 0) { finish(j->task, 0, 4, -1, tries, t0); return; }
            cur_nudged = 1; nt = 0;        /* the pile moved: earlier points mean nothing now */
        }
    }
    if (HELP) {
        int g = ask_help(j, &item, &tries);
        if (g == 1) { finish(j->task, 1, 4, item, tries, t0); return; }
    }
    finish(j->task, 0, 4, -1, tries, t0);       /* exception: the brain parks the tote */
}

/*@end*/

static void *worker(void *arg)
{
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&mu);
        while (!job_ready && !quit_flag) pthread_cond_wait(&cv_job, &mu);
        if (quit_flag) { pthread_mutex_unlock(&mu); return NULL; }
        vr_cell_cmd_t j = job; job_ready = 0;
        pthread_mutex_unlock(&mu);
        do_pick(&j);
    }
}

static void *joints(void *arg)
{
    (void)arg;
    struct timespec ts = { 0, 33333333 };
    for (;;) {
        nanosleep(&ts, NULL);
        double q[6]; v3 t; int g;
        if (!arm_snapshot6(q, &t, &g)) continue;
        /* v2.2: six joints of the scaled baby arm: yaw, shoulder, elbow, wrist pitch, wrist roll (rad), gripper opening (m) */
        char sv[96] = ""; int c6[6];          /* owner Dec 14: with --servo-out, the six servo pulses this process drives */
        if (SERVO_OUT && servo_last(c6)) snprintf(sv, sizeof sv, ",\"servo\":[%d,%d,%d,%d,%d,%d],\"servo_mode\":\"%s\"", c6[0], c6[1], c6[2], c6[3], c6[4], c6[5], strcmp(SERVO_OUT, "dry") ? "i2c" : "dry");
        tele_send("joints", "\"cell\":%d,\"q\":[%.4f,%.4f,%.4f,%.4f,%.4f,%.4f],\"grip\":%d,\"tool\":[%.4f,%.4f,%.4f],\"eff\":\"%s\",\"arm\":\"%s\"%s",
                  CELL, q[0], q[1], q[2], q[3], q[4], q[5], g, t.x, t.y, t.z, tool_name(cur_tool), arm_is_baby() ? "baby_x6.25" : "v1", sv);
    }
    return NULL;
}

/* ---------------------------------------------------------------- messaging with the brain */
/*@region brain_link*/
/* sent = the state in the status this reply answers. A NONE / TO_MANUAL acknowledges DONE only if the brain saw
 * DONE: a NONE that answered a BUSY status must not swallow a DONE the worker set while that reply travelled. */
static void handle(const vr_cell_cmd_t *c, int sent)
{
    if (c->magic != VR_MAGIC_CMD) return;
    pthread_mutex_lock(&mu);
    switch (c->action) {
    case VR_A_PICK:
        if ((st.state == VR_C_IDLE || ((st.state == VR_C_DONE_OK || st.state == VR_C_DONE_FAIL) && c->task != st.task)) && c->task > 0) {
            job = *c; job_ready = 1; st.task = c->task; st.state = VR_C_BUSY; st.layer = 1; st.help_req = 0; dirty = 1;
            pthread_cond_broadcast(&cv_job);
        }
        break;
    case VR_A_HELP_ANSWER:
        if (st.state == VR_C_NEED_HELP && c->task == st.task) {
            help_x = c->help_x; help_y = c->help_y; help_ready = 1; pthread_cond_broadcast(&cv_job);
        }
        break;
    case VR_A_TO_MANUAL:
        if (c->task == st.task) {
            if (st.state == VR_C_NEED_HELP) { manual_flag = 1; pthread_cond_broadcast(&cv_job); }
            else if (st.state == VR_C_DONE_FAIL && sent == VR_C_DONE_FAIL) { st.state = VR_C_IDLE; dirty = 1; }
        }
        break;
    case VR_A_QUIT:
        quit_flag = 1; pthread_cond_broadcast(&cv_job); break;
    case VR_A_NONE:
        if ((st.state == VR_C_DONE_OK || st.state == VR_C_DONE_FAIL) && sent == st.state && c->task == st.task) { st.state = VR_C_IDLE; dirty = 1; }
        break;
    }
    pthread_mutex_unlock(&mu);
}

/*@end*/

static void usage(void)
{
    fprintf(stderr, "usage: vr_cell --cell N [--grasp rule|rule2|net] [--motion rt|fast|none] [--speed S] [--program FILE] [--human-assist|--no-help] [--prio P] [--quiet]\n");
    exit(2);
}

/* loop-test case E: ask a (misbehaving) skill for a plan every SKILL_PERIOD ms through the real fence path, on a
 * normal-priority thread, while the arm loop runs. Synthetic frame: an empty tote. */
static void *skill_loader(void *arg)
{
    (void)arg;
    static vsk_cli_t c; static vsk_req_t rq; static vsk_rep_t rp; static float z[200 * 134];
    vsk_cli_open(&c, SKILL_LOAD, CELL);
    for (int i = 0; i < 200 * 134; i++) z[i] = (float)FLOORZ;
    memset(&rq, 0, sizeof rq); rq.magic = VSK_MAGIC; rq.w = 200; rq.h = 134; rq.res = 0.003f; rq.zfloor = (float)FLOORZ;
    rq.x0 = -0.675f; rq.y0 = -0.701f; rq.tx0 = rq.x0; rq.ty0 = rq.y0; rq.tx1 = rq.x0 + 0.6f; rq.ty1 = rq.y0 + 0.402f;
    struct timespec ts = { SKILL_PERIOD / 1000, (SKILL_PERIOD % 1000) * 1000000L };
    for (;;) {
        int r = skill_call_fenced(&c, &rq, z, &rp, SKILL_WAIT_MS);
        sl_calls++; if (r == 1) sl_ok++; else if (r == 0 || r == -2) sl_late++; else sl_err++;
        nanosleep(&ts, NULL);
    }
    return NULL;
}

int main(int argc, char **argv)
{
    const char *prog = NULL;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
#define NEXT (i + 1 < argc ? argv[++i] : (usage(), ""))
        if (!strcmp(a, "--cell")) CELL = atoi(NEXT);
        else if (!strcmp(a, "--grasp")) { const char *v = NEXT; METHOD_NET = !strcmp(v, "net"); METHOD_R2 = !strcmp(v, "rule2");
            if (!strncmp(v, "ext:", 4)) { METHOD_EXT = 1; snprintf(EXT_NAME, sizeof EXT_NAME, "%s", v + 4); } }
        else if (!strcmp(a, "--suction-only")) SUCTION_ONLY = 1;
        else if (!strcmp(a, "--motion")) { const char *v = NEXT; MOTION = !strcmp(v, "fast") ? ARM_FAST : !strcmp(v, "none") ? ARM_NONE : ARM_RT; }
        else if (!strcmp(a, "--speed")) SPEED = atof(NEXT);
        else if (!strcmp(a, "--program")) prog = NEXT;
        else if (!strcmp(a, "--no-help")) HELP = 0;
        else if (!strcmp(a, "--human-assist")) HELP = 1;
        else if (!strcmp(a, "--prio")) PRIO = atoi(NEXT);
        else if (!strcmp(a, "--servo-out")) { SERVO_OUT = "i2c"; if (i + 1 < argc && !strcmp(argv[i + 1], "dry")) SERVO_OUT = argv[++i]; }
        else if (!strcmp(a, "--loop-hz")) { LOOP_HZ = atoi(NEXT); arm_set_hz(LOOP_HZ); }
        else if (!strcmp(a, "--loop-test")) LOOP_TEST = atoi(NEXT);
        else if (!strcmp(a, "--csv")) LOOP_CSV = NEXT;
        else if (!strcmp(a, "--skill-load")) SKILL_LOAD = NEXT;
        else if (!strcmp(a, "--skill-period-ms")) SKILL_PERIOD = atoi(NEXT);
        else if (!strcmp(a, "--quiet")) QUIET = 1;
        else usage();
    }
    /* control specs in force (CONTRACT v1.3): from the brain once it passes them; until then env vars.
     * VERRA_ARM_SPEED 0.5..2.5 m/s overrides the taught VMAX; VERRA_GRASP rule|net overrides --grasp */
    load_program(prog);
    const char *ev = getenv("VERRA_ARM_SPEED");
    if (ev && *ev) { double v = atof(ev); VMAX = v < 0.5 ? 0.5 : v > 2.5 ? 2.5 : v; }
    ev = getenv("VERRA_POLL_MS");
    if (ev && atoi(ev) > 0) POLL_NS = atoi(ev) * 1000000L;
    ev = getenv("VERRA_SAVE_FRAMES");
    if (ev && *ev) { if (!strcmp(ev, "fail")) { SAVE_FRAMES = 0; SAVE_FAIL = 1; } else SAVE_FRAMES = atoi(ev) != 0; }
    ev = getenv("VERRA_NET_SKIP");
    if (ev && *ev) NET_SKIP = (float)atof(ev);
    ev = getenv("VERRA_WATCH");
    if (ev && *ev) WATCH = atoi(ev) != 0;
    ev = getenv("VERRA_HUMAN_ASSIST");
    if (ev && *ev) HELP = atoi(ev) != 0 || !strcmp(ev, "true");
    ev = getenv("VERRA_GRASP");
    if (ev && *ev) { METHOD_NET = !strcmp(ev, "net"); METHOD_R2 = !strcmp(ev, "rule2"); }
    if (METHOD_NET && !gr_net_loaded()) { fprintf(stderr, "vr_cell: no trained net compiled in; use --grasp rule\n"); return 2; }
    if (MOTION == ARM_RT) SPEED = 1;
    signal(SIGPIPE, SIG_IGN);
    tele_open();
    load_skill_map();
    if (METHOD_EXT) vsk_cli_open(&EXT, EXT_NAME, CELL);
    world_open(&W);
    if (LOOP_TEST > 0) {
        /* timing test (PI.md): the arm loop alone, no world, no brain. The arm runs the taught cycle
         * (home -> over the bin -> down -> up -> over the order tote -> down -> up -> home) for LOOP_TEST seconds;
         * every tick's lateness is kept in memory and written to --csv at the end. */
        if (MOTION == ARM_NONE) MOTION = ARM_RT;
        arm_record((long)LOOP_TEST * LOOP_HZ + 1000);
        if (arm_start(MOTION, 1, PRIO, HOME) < 0) { fprintf(stderr, "vr_cell: arm loop failed\n"); return 1; }
        v3 bin = {-0.375, -0.70, FLOORZ + 0.05}, ord = {TOTE0.x + PITCH, TOTE0.y + PITCH / 2, TOTE0.z + 0.05};
        seg_t cyc[8]; v3 cur = HOME; int n = 0;
#define C(P,V,DW,G) do { v3 _p = (P); cyc[n] = (seg_t){_p, arm_movetime(cur, _p, (V)), DW, G, "test"}; n++; cur = _p; } while (0)
        C(((v3){bin.x, bin.y, BINTOP + 0.15}), VMAX, 0, 0); C(bin, 0.5, 0.18, 1); C(((v3){bin.x, bin.y, BINTOP + 0.15}), 0.6, 0, 1);
        C(((v3){ord.x, ord.y, TOTETOP + 0.15}), VMAX, 0, 1); C(ord, 0.5, 0.12, 0); C(((v3){ord.x, ord.y, TOTETOP + 0.15}), 0.6, 0, 0);
        C(HOME, VMAX, 0, 0);
#undef C
        if (SKILL_LOAD) { pthread_t ts; pthread_create(&ts, NULL, skill_loader, NULL); }
        uint64_t end = vr_now_ns() + (uint64_t)LOOP_TEST * 1000000000ull; int cycles = 0;
        while (vr_now_ns() < end) { if (arm_run(cyc, n) < 0) { fprintf(stderr, "unreachable test cycle\n"); return 1; } cycles++; }
        uint64_t ticks, missed; double p50, p99, mx; double qd[3];
        arm_loop_stats(&ticks, &p50, &p99, &mx, &missed); arm_joint_rates(qd);
        double wmean, wmax; arm_work_us(&wmean, &wmax);
        long w = LOOP_CSV ? arm_record_dump(LOOP_CSV, LOOP_HZ) : 0;
        printf("LOOPTEST target=%s rt=%s hz=%d seconds=%d cycles=%d ticks=%llu p50_us=%.0f p99_us=%.0f max_us=%.0f missed=%llu work_us_mean=%.1f work_us_max=%.1f qdot_max=%.2f,%.2f,%.2f skill=%s calls=%d ok=%d late=%d err=%d csv=%s rows=%ld\n",
               TARGET, arm_rt_ok() ? "SCHED_FIFO" : "normal", LOOP_HZ, LOOP_TEST, cycles, (unsigned long long)ticks, p50, p99, mx,
               (unsigned long long)missed, wmean, wmax, qd[0], qd[1], qd[2], SKILL_LOAD ? SKILL_LOAD : "-", sl_calls, sl_ok, sl_late, sl_err, LOOP_CSV ? LOOP_CSV : "-", w);
        return 0;
    }
    if (arm_start(MOTION, SPEED, PRIO, HOME) < 0) { fprintf(stderr, "vr_cell: arm loop failed\n"); return 1; }
    if (SERVO_OUT && servo_start(SERVO_OUT) < 0) { fprintf(stderr, "vr_cell: --servo-out failed\n"); return 1; }
    st.magic = VR_MAGIC_CELL; st.cell = CELL; st.state = VR_C_IDLE;
    pthread_t tw, tj;
    pthread_create(&tw, NULL, worker, NULL);
    if (MOTION != ARM_NONE) pthread_create(&tj, NULL, joints, NULL);
    printf("vr_cell %d up: grasp=%s arm_speed=%.2f m/s motion=%s speed=%.1f loop=%s human_assist=%s\n", CELL, METHOD_NET ? "net" : METHOD_R2 ? "rule2" : "rule", VMAX,
           MOTION == ARM_RT ? "rt" : MOTION == ARM_FAST ? "fast" : "none", SPEED,
           MOTION == ARM_NONE ? "off" : arm_rt_ok() ? "SCHED_FIFO" : "normal", HELP ? "on" : "off");
    fflush(stdout);

    char tag[32]; snprintf(tag, sizeof tag, "cell%d", CELL);
    vr_cli_t cli; if (vr_cli_open(&cli, tag) < 0) { perror("vr_cell: ipc"); return 1; }
    for (;;) {
        pthread_mutex_lock(&mu);
        if (!dirty) {
            struct timespec dl; clock_gettime(CLOCK_REALTIME, &dl);
            dl.tv_nsec += POLL_NS; while (dl.tv_nsec >= 1000000000L) { dl.tv_nsec -= 1000000000L; dl.tv_sec++; }
            pthread_cond_timedwait(&cv_dirty, &mu, &dl);
        }
        dirty = 0;
        st.t_ns = vr_now_ns();
        vr_cell_status_t s = st;
        int q = quit_flag;
        pthread_mutex_unlock(&mu);
        if (q) break;
        vr_cell_cmd_t c; memset(&c, 0, sizeof c);
        uint64_t tx = vr_now_ns();
        int got = vr_cli_xchg(&cli, &s, sizeof s, &c, sizeof c, 200);
        uint64_t rtt = vr_now_ns() - tx;
        if (got == 1) handle(&c, s.state);
        /* `cell watch` (v1.8 focus view): the structs exchanged with the brain and the arm loop's live lateness,
         * at most 10 Hz; on unless VERRA_WATCH=0. Sent from this thread, never from the 1 kHz loop. */
        if (WATCH && vr_now_ns() - last_watch >= 100000000ull) {
            unsigned wmax, wt; arm_window(&wmax, &wt);
            tele_send("watch", "\"cell\":%d,\"status\":{\"state\":%d,\"task\":%d,\"layer\":%d,\"help_req\":%d,\"g\":[%.3f,%.3f,%.3f]},"
                      "\"cmd\":%s{\"action\":%d,\"task\":%d,\"stock_tote\":%d,\"order_tote\":%d,\"slot\":%d}%s,\"rtt_us\":%.0f,"
                      "\"loop\":{\"late_max_us\":%u,\"ticks\":%u,\"rt\":\"%s\"},\"tool\":\"%s\"",
                      CELL, s.state, s.task, s.layer, s.help_req, s.gx, s.gy, s.gz, got == 1 ? "" : "null,\"cmd_last\":",
                      c.action, c.task, c.stock_tote, c.order_tote, c.slot, "", rtt / 1e3, wmax, wt,
                      MOTION == ARM_NONE ? "off" : arm_rt_ok() ? "SCHED_FIFO" : "normal", tool_name(cur_tool));
            last_watch = vr_now_ns();
        }
    }
    vr_cli_close(&cli);
    printf("vr_cell %d: quit\n", CELL);
    return 0;
}
