/* SPDX-License-Identifier: MIT
 * skill_ipc.c - see skill_ipc.h
 */
#include "skill_ipc.h"
static struct { uint32_t magic; vs_tool3_t t; } __attribute__((packed)) g_t3;
static int g_t3_on;
void vsk_cli_set_tool3(const vs_tool3_t *t) { if (t) { g_t3.magic = VSK_TOOL3_MAGIC; g_t3.t = *t; g_t3_on = 1; } else g_t3_on = 0; }
#include "ipc.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifdef __QNXNTO__
#include <sys/dispatch.h>
#include <sys/iomsg.h>
#include <sys/neutrino.h>

int vsk_cli_open(vsk_cli_t *c, const char *name, int cell)
{ (void)cell; memset(c, 0, sizeof *c); c->fd = -1; snprintf(c->name, sizeof c->name, "verra/skill/%s", name); return 0; }

int vsk_cli_call(vsk_cli_t *c, const vsk_req_t *rq, const float *z, vsk_rep_t *rp, int timeout_ms)
{
    if (c->fd == -1) { c->fd = name_open(c->name, 0); if (c->fd == -1) return -1; }
    iov_t siov[3], riov[1];
    SETIOV(&siov[0], (void *)rq, sizeof *rq); SETIOV(&siov[1], (void *)z, sizeof(float) * (size_t)rq->w * rq->h);
    SETIOV(&siov[2], (void *)&g_t3, sizeof g_t3);
    SETIOV(&riov[0], rp, sizeof *rp);
    struct sigevent ev; uint64_t to = (uint64_t)timeout_ms * 1000000ull;
    SIGEV_UNBLOCK_INIT(&ev);
    TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, &ev, &to, NULL);
    if (MsgSendv(c->fd, siov, g_t3_on ? 3 : 2, riov, 1) != -1) return 1;
    if (errno == ETIMEDOUT || errno == EINTR) return 0;
    name_close(c->fd); c->fd = -1; return -1;
}
void vsk_cli_close(vsk_cli_t *c) { if (c->fd != -1) name_close(c->fd); c->fd = -1; }
int vsk_runner_up(const char *name)
{ char n[64]; snprintf(n, sizeof n, "verra/skill/%s", name); int fd = name_open(n, 0); if (fd == -1) return 0; name_close(fd); return 1; }

int vsk_srv_open(vsk_srv_t *s, const char *name)
{
    memset(s, 0, sizeof *s); char n[64]; snprintf(n, sizeof n, "verra/skill/%s", name);
    s->attach = name_attach(NULL, n, 0); return s->attach ? 0 : -1;
}
int vsk_srv_recv(vsk_srv_t *s, void *buf, size_t len)
{
    name_attach_t *att = (name_attach_t *)s->attach;
    for (;;) {
        struct _msg_info info;
        rcvid_t id = MsgReceive(att->chid, buf, len, &info);
        if (id == -1) { if (errno == EINTR) continue; return -1; }
        if (id == 0) { struct _pulse *p = buf; if (p->code == _PULSE_CODE_DISCONNECT) ConnectDetach(p->scoid); continue; }
        uint16_t type = *(uint16_t *)buf;
        if (type == _IO_CONNECT) { MsgReply(id, EOK, NULL, 0); continue; }
        if (type <= _IO_MAX) { MsgError(id, ENOSYS); continue; }
        s->rcvid = id;
        return (int)(info.msglen < (ssize_t)len ? info.msglen : (ssize_t)len);
    }
}
int vsk_srv_reply(vsk_srv_t *s, const vsk_rep_t *rp) { return MsgReply((rcvid_t)s->rcvid, EOK, rp, sizeof *rp) == -1 ? -1 : 0; }

#else
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>

static void skill_path(char *out, size_t n, const char *name)
{
    const char *d = getenv("VERRA_SKILL_DIR");
    int w = (d && *d) ? snprintf(out, n, "%s/%s.sock", d, name) : snprintf(out, n, "/tmp/verra-skill-%s.sock", name);
    if (w < 0 || (size_t)w >= n) {     /* a cut-off socket path would make every call fail silently (qnx2, Dec 13) */
        fprintf(stderr, "verra skill: socket path for '%s' is %d chars, longer than %zu: use a shorter VERRA_SKILL_DIR\n", name, w, n - 1);
        out[0] = 0;
    }
}

int vsk_runner_up(const char *name) { char p[108]; skill_path(p, sizeof p, name); return access(p, F_OK) == 0; }
int vsk_cli_open(vsk_cli_t *c, const char *name, int cell)
{
    memset(c, 0, sizeof *c);
    snprintf(c->name, sizeof c->name, "%s", name);
    skill_path(c->srv, sizeof c->srv, name);
    static int seq; snprintf(c->path, sizeof c->path, "/tmp/verra-skc%d-%d-%d.sock", cell, (int)getpid(), seq++);   /* one per client */
    c->fd = socket(AF_UNIX, SOCK_DGRAM, 0);
    int big = 1 << 20; setsockopt(c->fd, SOL_SOCKET, SO_SNDBUF, &big, sizeof big); setsockopt(c->fd, SOL_SOCKET, SO_RCVBUF, &big, sizeof big);
    struct sockaddr_un a = { .sun_family = AF_UNIX }; snprintf(a.sun_path, sizeof a.sun_path, "%s", c->path);
    unlink(c->path);
    return bind(c->fd, (struct sockaddr *)&a, sizeof a) < 0 ? -1 : 0;
}

int vsk_cli_call(vsk_cli_t *c, const vsk_req_t *rq, const float *z, vsk_rep_t *rp, int timeout_ms)
{
    static unsigned char buf[sizeof(vsk_req_t) + sizeof(float) * VSK_MAX_PX + sizeof g_t3];
    size_t nz = sizeof(float) * (size_t)rq->w * rq->h;
    if (nz > sizeof(float) * VSK_MAX_PX) return -1;
    memcpy(buf, rq, sizeof *rq); memcpy(buf + sizeof *rq, z, nz);
    size_t extra = 0; if (g_t3_on) { memcpy(buf + sizeof *rq + nz, &g_t3, sizeof g_t3); extra = sizeof g_t3; }
    while (recv(c->fd, rp, sizeof *rp, MSG_DONTWAIT) > 0) ;          /* late replies from earlier calls */
    struct sockaddr_un a = { .sun_family = AF_UNIX }; snprintf(a.sun_path, sizeof a.sun_path, "%s", c->srv);
    if (sendto(c->fd, buf, sizeof *rq + nz + extra, 0, (struct sockaddr *)&a, sizeof a) < 0) return -1;
    uint64_t end = vr_now_ns() + (uint64_t)timeout_ms * 1000000ull;
    for (;;) {
        uint64_t now = vr_now_ns(); if (now >= end) return 0;
        struct pollfd pf = { .fd = c->fd, .events = POLLIN };
        int r = poll(&pf, 1, (int)((end - now) / 1000000ull) + 1);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return 0;
        if (recv(c->fd, rp, sizeof *rp, 0) == (ssize_t)sizeof *rp) return 1;
    }
}
void vsk_cli_close(vsk_cli_t *c) { if (c->fd >= 0) { close(c->fd); unlink(c->path); } c->fd = -1; }

int vsk_srv_open(vsk_srv_t *s, const char *name)
{
    memset(s, 0, sizeof *s); skill_path(s->path, sizeof s->path, name);
    s->fd = socket(AF_UNIX, SOCK_DGRAM, 0);
    int big = 1 << 20; setsockopt(s->fd, SOL_SOCKET, SO_RCVBUF, &big, sizeof big);
    struct sockaddr_un a = { .sun_family = AF_UNIX }; snprintf(a.sun_path, sizeof a.sun_path, "%s", s->path);
    unlink(s->path);
    return bind(s->fd, (struct sockaddr *)&a, sizeof a) < 0 ? -1 : 0;
}
int vsk_srv_recv(vsk_srv_t *s, void *buf, size_t len)
{
    struct sockaddr_un a; socklen_t al = sizeof a;
    ssize_t n = recvfrom(s->fd, buf, len, 0, (struct sockaddr *)&a, &al);
    if (n <= 0) return -1;
    snprintf(s->peer, sizeof s->peer, "%s", a.sun_path); return (int)n;
}
int vsk_srv_reply(vsk_srv_t *s, const vsk_rep_t *rp)
{
    struct sockaddr_un a = { .sun_family = AF_UNIX }; snprintf(a.sun_path, sizeof a.sun_path, "%s", s->peer);
    return sendto(s->fd, rp, sizeof *rp, 0, (struct sockaddr *)&a, sizeof a) < 0 ? -1 : 0;
}
#endif
