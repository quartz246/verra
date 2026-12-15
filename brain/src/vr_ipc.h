/* SPDX-License-Identifier: MIT
 * vr_ipc.h - brain <-> robot/cell link.
 *   QNX:   native message passing. Server name_attach(VR_NAME), MsgReceive, MsgReply;
 *          clients name_open + MsgSend (TimerTimeout-bounded). A client that dies is
 *          reported by the kernel as a _PULSE_CODE_DISCONNECT pulse.
 *   Linux: UNIX SOCK_SEQPACKET socket (abstract name), same structs, one message per
 *          packet; peer death = EOF on its connection (the Linux stand-in for the pulse).
 */
#ifndef VR_IPC_H
#define VR_IPC_H
#include <stddef.h>
#include <stdint.h>
#include "../../common/verra.h"

enum { VR_EV_TIMEOUT = 0, VR_EV_ROBOT = 1, VR_EV_CELL = 2, VR_EV_GONE = 3, VR_EV_OTHER = 4 };

typedef struct {
    int      kind;
    long     conn;          /* QNX scoid, Linux fd: identifies the client connection */
    long     rcvid;         /* QNX: reply id; Linux: fd */
    uint64_t rx_ns;         /* CLOCK_MONOTONIC at receive */
    int      pid;           /* sender's process id (QNX _msg_info.pid; Linux SO_PEERCRED on SEQPACKET, 0 for DGRAM) */
    union { vr_robot_status_t r; vr_cell_status_t c; } u;
} vr_ev_t;

typedef struct {
    uint64_t attach;        /* name_attach calls that succeeded */
    uint64_t rx_msgs;       /* MsgReceive returned a message (== client MsgSend count seen) */
    uint64_t replies;       /* MsgReply calls */
    uint64_t reply_err;
    uint64_t pulses_disc;   /* disconnect pulses (QNX) / EOF (Linux) */
    uint64_t junk;
} vr_ipc_stats_t;

typedef struct vr_srv vr_srv_t;
vr_srv_t  *vr_srv_open(const char *name);
int        vr_srv_wait(vr_srv_t *s, vr_ev_t *ev, int timeout_ms);  /* VR_EV_*, -1 error */
int        vr_srv_reply(vr_srv_t *s, const vr_ev_t *ev, const void *buf, size_t n);
void       vr_srv_stats(vr_srv_t *s, vr_ipc_stats_t *out);
void       vr_srv_close(vr_srv_t *s);    /* release the name (before exec / exit) */
const char *vr_ipc_api(void);

typedef struct { int fd; int coid; char name[96]; uint64_t sends, timeouts, reconnects; } vr_cli_t;
int  vr_cli_open(vr_cli_t *c, const char *name);
/* 1 = reply received, 0 = timeout (keep connection), -1 = server gone (reconnect later) */
int  vr_cli_call(vr_cli_t *c, const void *msg, size_t n, void *reply, size_t rn, int timeout_us);
void vr_cli_close(vr_cli_t *c);

uint64_t vr_now_ns(void);
#ifdef VR_FAST
void vr_fast_set_clock(uint64_t t);   /* fast simulation build only */
#endif
/* periodic loops sleep to an absolute deadline; on QNX also TIMER_PRECISE, or the kernel may round the wake-up
 * to its 1 ms tick */
#include <time.h>
#ifdef TIMER_PRECISE
#define VR_SLEEP_FLAGS (TIMER_ABSTIME | TIMER_PRECISE)
#else
#define VR_SLEEP_FLAGS TIMER_ABSTIME
#endif
const char *vr_ipc_name(void);   /* $VERRA_IPC_NAME or VR_NAME */
#endif
