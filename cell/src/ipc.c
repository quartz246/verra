/* SPDX-License-Identifier: MIT
 * ipc.c - see ipc.h. QNX part modelled on downbeat/common/db_ipc_qnx.c (ran on QNX 8.0 here).
 */
#include "ipc.h"
#include "../../common/verra.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

uint64_t vr_now_ns(void)
{
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

#ifdef __QNXNTO__
/* ======================================================================= QNX native message passing */
#include <sys/dispatch.h>
#include <sys/iomsg.h>
#include <sys/neutrino.h>
#include <sys/siginfo.h>

int vr_cli_open(vr_cli_t *c, const char *tag)
{
    (void)tag; memset(c, 0, sizeof *c); c->fd = -1; return 0;
}

int vr_cli_xchg(vr_cli_t *c, const void *msg, size_t len, void *reply, size_t rlen, int timeout_ms)
{
    if (c->fd == -1) {
        uint64_t now = vr_now_ns();
        if (now < c->next_try_ns) return 0;
        c->next_try_ns = now + 500000000ull;
        c->fd = name_open(VR_NAME, 0);
        if (c->fd == -1) return 0;
    }
    struct sigevent ev; uint64_t to = (uint64_t)timeout_ms * 1000000ull;
    SIGEV_UNBLOCK_INIT(&ev);
    TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, &ev, &to, NULL);
    if (MsgSend(c->fd, msg, len, reply, rlen) != -1) return 1;
    if (errno == ETIMEDOUT || errno == EINTR) return 0;
    name_close(c->fd); c->fd = -1;          /* brain died: look the name up again later */
    return 0;
}

void vr_cli_close(vr_cli_t *c) { if (c->fd != -1) { name_close(c->fd); c->fd = -1; } }

typedef union { uint16_t type; struct _pulse pulse; unsigned char raw[256]; } rxbuf_t;

int vr_srv_open(vr_srv_t *s)
{
    memset(s, 0, sizeof *s); s->fd = -1;
    name_attach_t *a = name_attach(NULL, VR_NAME, 0);
    if (!a) return -1;
    s->attach = a; return 0;
}

int vr_srv_recv(vr_srv_t *s, void *buf, size_t len, vr_peer_t *p, int timeout_ms)
{
    name_attach_t *att = (name_attach_t *)s->attach;
    uint64_t deadline = vr_now_ns() + (uint64_t)timeout_ms * 1000000ull;
    for (;;) {
        rxbuf_t m; struct _msg_info info; struct sigevent ev;
        uint64_t now = vr_now_ns();
        if (now >= deadline) return 0;
        uint64_t rel = deadline - now;              /* relative timeout, re-armed every pass */
        SIGEV_UNBLOCK_INIT(&ev);
        TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_RECEIVE, &ev, &rel, NULL);
        rcvid_t id = MsgReceive(att->chid, &m, sizeof m, &info);
        if (id == -1) { if (errno == ETIMEDOUT) return 0; if (errno == EINTR) continue; return -1; }
        if (id == 0) {
            if (m.pulse.code == _PULSE_CODE_DISCONNECT) { ConnectDetach(m.pulse.scoid); return VR_RX_DISCONNECT; }
            continue;
        }
        if (m.type == _IO_CONNECT) { MsgReply(id, EOK, NULL, 0); continue; }
        if (m.type <= _IO_MAX) { MsgError(id, ENOSYS); continue; }
        size_t n = (size_t)info.msglen < len ? (size_t)info.msglen : len;
        memcpy(buf, &m, n);
        p->rcvid = id; p->len = (int)n;
        return (int)n;
    }
}

int vr_srv_reply(vr_srv_t *s, vr_peer_t *p, const void *msg, size_t len)
{
    (void)s; return MsgReply((rcvid_t)p->rcvid, EOK, msg, len) == -1 ? -1 : 0;
}

void vr_srv_close(vr_srv_t *s) { if (s->attach) { name_detach((name_attach_t *)s->attach, 0); s->attach = NULL; } }

#else
/* ======================================================================= Linux: UNIX datagram sockets */
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>

static const char *srv_path(void)
{
    const char *p = getenv("VERRA_BRAIN_SOCK");
    return p && *p ? p : "/tmp/verra-brain.sock";
}

int vr_cli_open(vr_cli_t *c, const char *tag)
{
    memset(c, 0, sizeof *c);
    snprintf(c->srv, sizeof c->srv, "%s", srv_path());
    snprintf(c->path, sizeof c->path, "%s.%s.%d", c->srv, tag ? tag : "cli", (int)getpid());
    c->fd = socket(AF_UNIX, SOCK_DGRAM, 0);
    if (c->fd < 0) return -1;
    struct sockaddr_un a = { .sun_family = AF_UNIX };
    snprintf(a.sun_path, sizeof a.sun_path, "%s", c->path);
    unlink(c->path);
    if (bind(c->fd, (struct sockaddr *)&a, sizeof a) < 0) { close(c->fd); c->fd = -1; return -1; }
    return 0;
}

int vr_cli_xchg(vr_cli_t *c, const void *msg, size_t len, void *reply, size_t rlen, int timeout_ms)
{
    if (c->fd < 0) return -1;
    struct sockaddr_un a = { .sun_family = AF_UNIX };
    snprintf(a.sun_path, sizeof a.sun_path, "%s", c->srv);
    unsigned char junk[512];
    while (recv(c->fd, junk, sizeof junk, MSG_DONTWAIT) > 0) ;     /* drop stale replies */
    if (sendto(c->fd, msg, len, 0, (struct sockaddr *)&a, sizeof a) < 0) return 0;  /* no brain */
    uint64_t end = vr_now_ns() + (uint64_t)timeout_ms * 1000000ull;
    for (;;) {
        uint64_t now = vr_now_ns(); if (now >= end) return 0;
        struct pollfd pf = { .fd = c->fd, .events = POLLIN };
        int r = poll(&pf, 1, (int)((end - now) / 1000000ull) + 1);
        if (r <= 0) { if (r < 0 && errno == EINTR) continue; return 0; }
        ssize_t n = recv(c->fd, reply, rlen, 0);
        if (n == (ssize_t)rlen) return 1;
    }
}

void vr_cli_close(vr_cli_t *c) { if (c->fd >= 0) { close(c->fd); unlink(c->path); c->fd = -1; } }

int vr_srv_open(vr_srv_t *s)
{
    memset(s, 0, sizeof *s);
    snprintf(s->path, sizeof s->path, "%s", srv_path());
    s->fd = socket(AF_UNIX, SOCK_DGRAM, 0);
    if (s->fd < 0) return -1;
    struct sockaddr_un a = { .sun_family = AF_UNIX };
    snprintf(a.sun_path, sizeof a.sun_path, "%s", s->path);
    unlink(s->path);
    if (bind(s->fd, (struct sockaddr *)&a, sizeof a) < 0) return -1;
    return 0;
}

int vr_srv_recv(vr_srv_t *s, void *buf, size_t len, vr_peer_t *p, int timeout_ms)
{
    struct pollfd pf = { .fd = s->fd, .events = POLLIN };
    int r = poll(&pf, 1, timeout_ms);
    if (r == 0) return 0;
    if (r < 0) return errno == EINTR ? 0 : -1;
    struct sockaddr_un a; socklen_t al = sizeof a;
    ssize_t n = recvfrom(s->fd, buf, len, 0, (struct sockaddr *)&a, &al);
    if (n <= 0) return 0;
    snprintf(p->path, sizeof p->path, "%s", a.sun_path); p->len = (int)n;
    return (int)n;
}

int vr_srv_reply(vr_srv_t *s, vr_peer_t *p, const void *msg, size_t len)
{
    struct sockaddr_un a = { .sun_family = AF_UNIX };
    snprintf(a.sun_path, sizeof a.sun_path, "%s", p->path);
    return sendto(s->fd, msg, len, 0, (struct sockaddr *)&a, sizeof a) < 0 ? -1 : 0;
}

void vr_srv_close(vr_srv_t *s) { if (s->fd >= 0) { close(s->fd); unlink(s->path); s->fd = -1; } }
#endif
