/* SPDX-License-Identifier: MIT
 * arm.h - the arm's 1 kHz control loop (from cell.c): SCHED_FIFO thread, absolute-time sleep, IK every tick,
 * minimum-jerk Cartesian moves. Always running (holds position when idle), like a servo loop.
 */
#ifndef VR_ARM_H
#define VR_ARM_H
#include <stdint.h>

typedef struct { double x, y, z; } v3;
typedef struct { v3 p; double dur, dwell; int grip; const char *tag; } seg_t;

enum { ARM_RT = 0, ARM_FAST, ARM_NONE };

/* mode ARM_RT: real time; ARM_FAST: every duration divided by speed (loop still 1 kHz);
 * ARM_NONE: no motion at all (bulk grasp evaluation; the log says so). prio: SCHED_FIFO priority. */
int  arm_start(int mode, double speed, int prio, v3 home);
int  arm_ik(v3 t, double q[4]);                      /* 0 reachable (within every joint limit) */
/* the arm is the scaled QNX Baby Robot Arm chain (BABY_ARM.md); VERRA_ARM=v1 selects the previous arm */
int  arm_is_baby(void);
void arm_set_tool(double yaw, double open);          /* finger yaw (wrist roll) and opening (gripper) for the next moves */
int  arm_snapshot6(double q6[6], v3 *tool, int *grip); /* yaw, shoulder, elbow, wrist pitch, wrist roll, gripper opening (m) */
void arm_reach_stats(long *calls, long *lost);
long arm_run_fails(void);
long arm_swing_violations(void);                      /* paths refused by the floor-safety swing rule (BABY_ARM.md) */                            /* paths refused because a point was out of reach (must stay 0) */       /* IK calls; targets the previous arm reached that this one cannot */
double arm_movetime(v3 a, v3 b, double vmax);
/* run a path from the current position; blocks the caller (not the loop) until done. 0 ok, -1 unreachable */
int  arm_run(const seg_t *s, int n);
int  arm_check(const seg_t *s, int n);                 /* would arm_run accept this path? (nothing moves) */
/* --motion none only: planned seconds of all moves since the last reset (the shift-time model of a pick) */
double arm_model_s(void); void arm_model_reset(void);
v3   arm_pos(void);
/* lateness of the loop since the last call: ticks, p50/p99/max microseconds, ticks later than one period */
void arm_loop_stats(uint64_t *ticks, double *p50, double *p99, double *mx, uint64_t *missed);
/* latest command for telemetry (lock-free snapshot). returns 1 while a path runs */
int  arm_snapshot(double q[4], v3 *tool, int *grip);
void arm_record(long n);                              /* keep the lateness of the next n ticks (call before arm_start) */
long arm_record_dump(const char *path, double hz);    /* write tick,t_s,late_us CSV; returns ticks written */
void arm_work_us(double *mean, double *max);          /* per-tick compute time up to the last arm_loop_stats */
void arm_set_hz(int hz);                             /* loop rate, 100..2000 Hz (default 1000) */
int  arm_rt_ok(void);                                /* 1 if SCHED_FIFO was granted */
void arm_window(unsigned *max_us, unsigned *ticks);
void arm_joint_rates(double qd[3]);                  /* worst yaw/shoulder/elbow rate (rad/s) up to the last arm_loop_stats */  /* worst lateness (us) and ticks since the last call */
#endif
