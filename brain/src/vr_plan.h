/* SPDX-License-Identifier: MIT
 * vr_plan.h - floor map, directed road graph, reservation table, space-time A*.
 *
 * Time is cut into ticks; one tick = the time to drive one grid cell (VR_CELL_M).
 * A robot moving a->b during tick t occupies BOTH a and b for the whole tick; waiting at a
 * occupies a. No two robots may occupy the same cell in the same tick. This rule alone keeps
 * robot centres >= one cell (VR_CELL_M) apart at every instant (checked independently in the brain).
 * A robot whose plan has ended is parked: it owns its cell from that tick on until it replans.
 */
#ifndef VR_PLAN_H
#define VR_PLAN_H
#include <stdint.h>
#include "../../common/verra.h"     /* VR_CELL_M: one grid cell, metres */

#define MAP_MAXW 128
#define MAP_MAXH 80
#define MAP_MAXC (MAP_MAXW * MAP_MAXH)
#define RES_HZ   512           /* reservation ring, ticks (> PLAN_WIN + margin) */
#define PLAN_WIN 400           /* longest plan searched, ticks */
#define PLAN_MAX 420           /* steps stored per robot */

enum { D_E = 1, D_N = 2, D_W = 4, D_S = 8 };
#define LANE_Q 5               /* queue cells kept in front of a dock (q[0] farthest; -1 = none) */

typedef struct {
    int  w, h;
    char g[MAP_MAXC];          /* contract chars, index y*w+x, row 0 = bottom */
    uint8_t dirs[MAP_MAXC];    /* allowed moves out of the cell */
    uint8_t svc[MAP_MAXC];     /* extra moves for service (order-tote) trips only */
    int  ncells;
    struct { int dock, oacc, ostand, base, q[LANE_Q], lane_in, odock, oq[LANE_Q]; } cell[8];
    int  ncellpos;                             /* cell positions in the floor file (the brain uses the first ncells) */
    struct { int dock, q[LANE_Q]; } manual, outbound, outs[4];   /* outbound = outs[0]; a floor may have up to 4 */
    int  nouts;
    struct { int dock, q[LANE_Q]; } empties; int has_empties;   /* v2.1: the empty-order-tote stack ('E'), optional */
    struct { int dock, q[LANE_Q]; } receiving, receivings[2]; int has_receiving, nreceiving;   /* receiving docks ('R', optional, up to 2): stock totes are refilled there; receiving = receivings[0] */
    char name[32], outbound_label[32];
    struct { char name[24]; int x0, y0, x1, y1; } zones[8]; int nzones;
    int  walk[MAP_MAXH * 2]; int nwalk;      /* walkway cells, in walking order */
    int  pockets[MAP_MAXC / 4]; int npockets;
    int  slots[MAP_MAXC / 2]; int slot_acc[MAP_MAXC / 2]; int nslots;   /* rack slots + access cell */
} vr_map_t;

void map_build(vr_map_t *m, int w, int h, int ncells);
int  map_check(const vr_map_t *m, char *err, int errn);      /* strong connectivity; 0 ok */
/* floor file (see tools/gen_floor.py). 0 ok; else err holds a reason a person or an agent can act on */
int  map_load(vr_map_t *m, const char *path, int ncells, char *err, int errn);
/* full validation of a loaded floor for a fleet: connectivity, docks, lanes, parking, racks, walkway */
int  map_validate(const vr_map_t *m, int robots, char *err, int errn);
static inline char map_public_char(char c) { return (c == '>' || c == '<' || c == '^' || c == 'v' || (c >= 'a' && c <= 'd')) ? '.' : c; }
static inline float cx(const vr_map_t *m, int c) { return ((c % m->w) + 0.5f) * VR_CELL_M; }
static inline float cy(const vr_map_t *m, int c) { return ((c / m->w) + 0.5f) * VR_CELL_M; }
int  map_cell_at(const vr_map_t *m, float x, float y);

/* reservation state */
typedef struct {
    int      nc;                        /* cells in the map */
    int32_t *rt;                        /* [RES_HZ][nc] tick stamp */
    int16_t *ro;                        /* [RES_HZ][nc] owner robot */
    int16_t  park_owner[MAP_MAXC];      /* -1 none */
    int64_t  park_from[MAP_MAXC];
    uint8_t  zone[MAP_MAXC];            /* 1 = blocked for new plans (person zone) */
} vr_res_t;

/* how the robot moves during one step (step i: c[i] at s[i] -> c[i+1] at s[i+1]) */
enum { PROF_WAIT = 0, PROF_CRUISE, PROF_ACCEL, PROF_DECEL, PROF_STARTSTOP, PROF_TURN };
typedef struct {
    int     n;                 /* number of steps; cells c[0..n], ticks s[0..n] */
    int     c[PLAN_MAX + 1];
    int64_t s[PLAN_MAX + 1];
    int8_t  prof[PLAN_MAX + 1];  /* motion profile of step i */
    int8_t  face[PLAN_MAX + 1];  /* heading at boundary i: 0 E, 1 N, 2 W, 3 S */
} vr_path_t;
static inline int prof_ends_at_rest(int p) { return p == PROF_WAIT || p == PROF_DECEL || p == PROF_STARTSTOP || p == PROF_TURN; }
/* motion model of the planner: one cruise cell per tick; start = 2 ticks of constant acceleration up to cruise
 * speed; stop = 2 ticks of constant braking; a one-cell start-and-stop = 3 ticks; turning in place = turn90
 * ticks per 90 degrees, only at rest. */
void plan_set_motion(int turn90_ticks);   /* 0 = motion model off: one cell per tick, no turns or ramps (the original planner) */

int  res_init(vr_res_t *r, int ncells);
int  res_free(const vr_res_t *r, int cell, int64_t t, int self);
void res_take_path(vr_res_t *r, const vr_path_t *p, int self);      /* reserve + park at end */
void res_drop_path(vr_res_t *r, const vr_path_t *p, int self, int64_t from_tick);
void res_park(vr_res_t *r, int cell, int64_t from, int self);
void res_unpark(vr_res_t *r, int cell, int self);
int  res_can_park(const vr_res_t *r, int cell, int64_t from, int self, int64_t now_tick);

/* distance-to-goal cache (reverse BFS, ignores time) */
const uint16_t *dist_to(const vr_map_t *m, int goal);
#define DIST_INF 0xFFFF

/* space-time A*: from (start, t0) to goal, park there. 1 = found (path filled), 0 = no path. */
typedef struct { uint64_t searches, found, failed, expanded; double ms_total, ms_max; uint64_t fail_nopath, fail_budget, fail_nodes, fail_window, fail_len; } vr_plan_stats_t;   /* fail_*: why a search failed */
int  plan_path(const vr_map_t *m, vr_res_t *r, int self, int start, int start_face, int64_t t0, int goal,
               int service, int64_t now_tick, vr_path_t *out, vr_plan_stats_t *ps);
#endif
