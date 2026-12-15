/* SPDX-License-Identifier: MIT
 * vr_ipc.c - see vr_ipc.h. One file, two implementations (__QNXNTO__ / Linux).
 */
#define _GNU_SOURCE
#include "vr_ipc.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#ifdef VR_FAST
/* fast simulation build: one virtual clock, advanced by the brain's main loop as fast as the work allows */
static volatile uint64_t g_vclock = 1000000000000ull;
uint64_t vr_now_ns(void) { return __atomic_load_n(&g_vclock, __ATOMIC_ACQUIRE); }
void vr_fast_set_clock(uint64_t t) { __atomic_store_n(&g_vclock, t, __ATOMIC_RELEASE); }
#else
uint64_t vr_now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}
#endif

const char *vr_ipc_name(void)
{
    const char *n = getenv("VERRA_IPC_NAME");
    return (n && *n) ? n : VR_NAME;
}

static int classify(const void *buf, ssize_t len)
{
    uint32_t magic;
    if (len < 4) return VR_EV_OTHER;
    memcpy(&magic, buf, 4);
    if (magic == VR_MAGIC_ROBOT && len == (ssize_t)sizeof(vr_robot_status_t)) return VR_EV_ROBOT;
    if (magic == VR_MAGIC_CELL && len == (ssize_t)sizeof(vr_cell_status_t)) return VR_EV_CELL;
    return VR_EV_OTHER;
}

#ifdef __QNXNTO__
/* ===================================================================== QNX */
#include <sys/dispatch.h>
#include <sys/iomsg.h>
#include <sys/neutrino.h>
#include <sys/siginfo.h>

struct vr_srv { name_attach_t *att; vr_ipc_stats_t st; };

typedef union {
    uint16_t type;
    struct _pulse pulse;
    vr_robot_status_t r;
    vr_cell_status_t c;
    unsigned char raw[256];
} rxbuf_t;

const char *vr_ipc_api(void) { return "qnx-native"; }

vr_srv_t *vr_srv_open(const char *name)
{
    vr_srv_t *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->att = name_attach(NULL, name, 0);
    if (!s->att) { free(s); return NULL; }
    s->st.attach = 1;
    return s;
}

int vr_srv_wait(vr_srv_t *s, vr_ev_t *ev, int timeout_ms)
{
    uint64_t deadline = vr_now_ns() + (uint64_t)(timeout_ms < 0 ? 0 : timeout_ms) * 1000000ull;
    for (;;) {
        rxbuf_t msg;
        struct _msg_info info;
        struct sigevent sev;
        rcvid_t rcvid;
        if (timeout_ms >= 0) {
            /* relative timeout, re-armed before every receive (an absolute one did not fire for qnx3 in the VM) */
            uint64_t now = vr_now_ns();
            uint64_t rel = deadline > now ? deadline - now : 1000;
            SIGEV_UNBLOCK_INIT(&sev);
            TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_RECEIVE, &sev, &rel, NULL);
        }
        rcvid = MsgReceive(s->att->chid, &msg, sizeof msg, &info);
        if (rcvid == -1) {
            if (errno == ETIMEDOUT) return VR_EV_TIMEOUT;
            if (errno == EINTR) continue;
            return -1;
        }
        if (rcvid == 0) {
            if (msg.pulse.code == _PULSE_CODE_DISCONNECT) {
                ev->kind = VR_EV_GONE;
                ev->conn = msg.pulse.scoid;
                ev->rcvid = 0;
                ev->rx_ns = vr_now_ns();
                ConnectDetach(msg.pulse.scoid);
                s->st.pulses_disc++;
                return VR_EV_GONE;
            }
            continue;
        }
        if (msg.type == _IO_CONNECT) { MsgReply(rcvid, EOK, NULL, 0); continue; }
        if (msg.type <= _IO_MAX) { MsgError(rcvid, ENOSYS); continue; }
        ev->rx_ns = vr_now_ns();
        ev->kind = classify(&msg, info.msglen);
        if (ev->kind == VR_EV_OTHER) { MsgError(rcvid, EINVAL); s->st.junk++; continue; }
        s->st.rx_msgs++;
        ev->conn = info.scoid;
        ev->rcvid = rcvid;
        ev->pid = info.pid;
        if (ev->kind == VR_EV_ROBOT) memcpy(&ev->u.r, &msg.r, sizeof msg.r);
        else memcpy(&ev->u.c, &msg.c, sizeof msg.c);
        return ev->kind;
    }
}

int vr_srv_reply(vr_srv_t *s, const vr_ev_t *ev, const void *buf, size_t n)
{
    if (MsgReply(ev->rcvid, EOK, buf, n) == -1) { s->st.reply_err++; return -1; }
    s->st.replies++;
    return 0;
}

void vr_srv_stats(vr_srv_t *s, vr_ipc_stats_t *out) { *out = s->st; }
void vr_srv_close(vr_srv_t *s) { if (s && s->att) { name_detach(s->att, 0); s->att = NULL; } }

int vr_cli_open(vr_cli_t *c, const char *name)
{
    memset(c, 0, sizeof *c);
    c->fd = -1;
    strncpy(c->name, name, sizeof c->name - 1);
    c->coid = name_open(c->name, 0);
    return c->coid == -1 ? -1 : 0;
}

int vr_cli_call(vr_cli_t *c, const void *msg, size_t n, void *reply, size_t rn, int timeout_us)
{
    struct sigevent sev;
    uint64_t to = (uint64_t)timeout_us * 1000ull;
    if (c->coid == -1) {
        c->coid = name_open(c->name, 0);
        if (c->coid == -1) return -1;
        c->reconnects++;
    }
    SIGEV_UNBLOCK_INIT(&sev);
    TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, &sev, &to, NULL);
    c->sends++;
    if (MsgSend(c->coid, msg, n, reply, rn) != -1) return 1;
    if (errno == ETIMEDOUT || errno == EINTR) { c->timeouts++; return 0; }
    name_close(c->coid);
    c->coid = -1;
    return -1;
}

void vr_cli_close(vr_cli_t *c)
{
    if (c->coid != -1) name_close(c->coid);
    c->coid = -1;
}

#else
/* =================================================================== Linux */
#include <poll.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <sys/un.h>

#define MAXQ 512
#define MAXPEER 64
struct vr_srv {
    int lfd, ep, dfd;                       /* dfd: DGRAM socket at $VERRA_BRAIN_SOCK (cells, contract v1.4) */
    struct sockaddr_un peer[MAXPEER]; socklen_t peerlen[MAXPEER]; int npeer;
    struct epoll_event evs[MAXQ];
    int nready, iready;
    vr_ipc_stats_t st;
};

const char *vr_ipc_api(void) { return "linux-unix-seqpacket"; }

static socklen_t mkaddr(struct sockaddr_un *a, const char *name)
{
    size_t n = strlen(name);
    if (n > sizeof a->sun_path - 2) n = sizeof a->sun_path - 2;
    memset(a, 0, sizeof *a);
    a->sun_family = AF_UNIX;
    a->sun_path[0] = 0;                 /* abstract namespace: no file left behind */
    memcpy(a->sun_path + 1, name, n);
    return (socklen_t)(offsetof(struct sockaddr_un, sun_path) + 1 + n);
}

vr_srv_t *vr_srv_open(const char *name)
{
    struct sockaddr_un a;
    socklen_t al = mkaddr(&a, name);
    vr_srv_t *s = calloc(1, sizeof *s);
    struct epoll_event e = { .events = EPOLLIN };
    if (!s) return NULL;
    s->lfd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    if (s->lfd < 0 || bind(s->lfd, (struct sockaddr *)&a, al) < 0 || listen(s->lfd, 256) < 0) {
        if (s->lfd >= 0) close(s->lfd);
        free(s);
        return NULL;
    }
    s->ep = epoll_create1(EPOLL_CLOEXEC);
    e.data.fd = s->lfd;
    epoll_ctl(s->ep, EPOLL_CTL_ADD, s->lfd, &e);
    /* datagram endpoint for clients that bind their own path (qnx3 vr_cell) */
    {
        const char *path = getenv("VERRA_BRAIN_SOCK");
        if (!path || !*path) path = "/tmp/verra-brain.sock";
        struct sockaddr_un da; memset(&da, 0, sizeof da); da.sun_family = AF_UNIX;
        snprintf(da.sun_path, sizeof da.sun_path, "%s", path);
        unlink(path);
        s->dfd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
        if (s->dfd >= 0 && bind(s->dfd, (struct sockaddr *)&da, sizeof da) == 0) {
            struct epoll_event de = { .events = EPOLLIN };
            de.data.fd = s->dfd;
            epoll_ctl(s->ep, EPOLL_CTL_ADD, s->dfd, &de);
        } else { if (s->dfd >= 0) close(s->dfd); s->dfd = -1; }
    }
    /* datagram endpoint for clients that bind their own path (qnx3 vr_cell) */
    {
        const char *path = getenv("VERRA_BRAIN_SOCK");
        if (!path || !*path) path = "/tmp/verra-brain.sock";
        struct sockaddr_un da; memset(&da, 0, sizeof da); da.sun_family = AF_UNIX;
        snprintf(da.sun_path, sizeof da.sun_path, "%s", path);
        unlink(path);
        s->dfd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
        if (s->dfd >= 0 && bind(s->dfd, (struct sockaddr *)&da, sizeof da) == 0) {
            struct epoll_event de = { .events = EPOLLIN };
            de.data.fd = s->dfd;
            epoll_ctl(s->ep, EPOLL_CTL_ADD, s->dfd, &de);
        } else { if (s->dfd >= 0) close(s->dfd); s->dfd = -1; }
    }
    s->st.attach = 1;
    return s;
}

int vr_srv_wait(vr_srv_t *s, vr_ev_t *ev, int timeout_ms)
{
    uint64_t deadline = vr_now_ns() + (uint64_t)(timeout_ms < 0 ? 0 : timeout_ms) * 1000000ull;
    for (;;) {
        if (s->iready >= s->nready) {
            uint64_t now = vr_now_ns();
            int to = now >= deadline ? 0 : (int)((deadline - now + 999999) / 1000000);
            s->iready = 0;
            s->nready = epoll_wait(s->ep, s->evs, MAXQ, to);
            if (s->nready < 0) { s->nready = 0; if (errno == EINTR) continue; return -1; }
            if (s->nready == 0) return VR_EV_TIMEOUT;
        }
        struct epoll_event *e = &s->evs[s->iready++];
        int fd = e->data.fd;
        if (fd == s->lfd) {
            int cfd = accept4(s->lfd, NULL, NULL, SOCK_CLOEXEC);
            if (cfd >= 0) {
                struct epoll_event ce = { .events = EPOLLIN | EPOLLRDHUP };
                ce.data.fd = cfd;
                epoll_ctl(s->ep, EPOLL_CTL_ADD, cfd, &ce);
            }
            continue;
        }
        unsigned char buf[256];
        if (fd == s->dfd && fd >= 0) {
            struct sockaddr_un from; socklen_t fl = sizeof from;
            ssize_t dn = recvfrom(fd, buf, sizeof buf, MSG_DONTWAIT, (struct sockaddr *)&from, &fl);
            if (dn <= 0) continue;
            s->iready--;     /* keep this socket at the head of the ready list until it is drained */
            int k;
            for (k = 0; k < s->npeer; k++) if (s->peerlen[k] == fl && !memcmp(&s->peer[k], &from, fl)) break;
            if (k == s->npeer) { if (s->npeer < MAXPEER) { s->peer[k] = from; s->peerlen[k] = fl; s->npeer++; } else k = MAXPEER - 1; }
            ev->rx_ns = vr_now_ns();
            ev->kind = classify(buf, dn);
            if (ev->kind == VR_EV_OTHER) { s->st.junk++; continue; }
            s->st.rx_msgs++;
            ev->conn = -(k + 1); ev->rcvid = -(k + 1); ev->pid = 0;
            if (ev->kind == VR_EV_ROBOT) memcpy(&ev->u.r, buf, sizeof ev->u.r);
            else memcpy(&ev->u.c, buf, sizeof ev->u.c);
            return ev->kind;
        }
        ssize_t n = recv(fd, buf, sizeof buf, MSG_DONTWAIT);
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) continue;
        if (n <= 0) {
            epoll_ctl(s->ep, EPOLL_CTL_DEL, fd, NULL);
            close(fd);
            /* forget any later queued event for this fd */
            for (int i = s->iready; i < s->nready; i++) if (s->evs[i].data.fd == fd) s->evs[i].data.fd = -1;
            ev->kind = VR_EV_GONE; ev->conn = fd; ev->rcvid = -1; ev->rx_ns = vr_now_ns();
            s->st.pulses_disc++;
            return VR_EV_GONE;
        }
        if (fd < 0) continue;
        ev->rx_ns = vr_now_ns();
        ev->kind = classify(buf, n);
        if (ev->kind == VR_EV_OTHER) { s->st.junk++; continue; }
        s->st.rx_msgs++;
        ev->conn = fd; ev->rcvid = fd;
        { struct ucred cr; socklen_t cl = sizeof cr; ev->pid = getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cr, &cl) == 0 ? (int)cr.pid : 0; }
        if (ev->kind == VR_EV_ROBOT) memcpy(&ev->u.r, buf, sizeof ev->u.r);
        else memcpy(&ev->u.c, buf, sizeof ev->u.c);
        return ev->kind;
    }
}

int vr_srv_reply(vr_srv_t *s, const vr_ev_t *ev, const void *buf, size_t n)
{
    if (ev->rcvid < 0) {
        int k = (int)(-ev->rcvid - 1);
        if (k >= s->npeer || sendto(s->dfd, buf, n, MSG_DONTWAIT, (struct sockaddr *)&s->peer[k], s->peerlen[k]) != (ssize_t)n) { s->st.reply_err++; return -1; }
        s->st.replies++;
        return 0;
    }
    if (send((int)ev->rcvid, buf, n, MSG_DONTWAIT | MSG_NOSIGNAL) != (ssize_t)n) { s->st.reply_err++; return -1; }
    s->st.replies++;
    return 0;
}

void vr_srv_stats(vr_srv_t *s, vr_ipc_stats_t *out) { *out = s->st; }
void vr_srv_close(vr_srv_t *s)
{
    if (!s) return;
    if (s->lfd >= 0) close(s->lfd);
    if (s->dfd >= 0) {
        struct sockaddr_un a; socklen_t l = sizeof a;
        if (getsockname(s->dfd, (struct sockaddr *)&a, &l) == 0 && a.sun_path[0]) unlink(a.sun_path);
        close(s->dfd);
    }
    if (s->ep >= 0) close(s->ep);
    s->lfd = s->dfd = s->ep = -1;
}

static int cli_connect(vr_cli_t *c)
{
    struct sockaddr_un a;
    socklen_t al = mkaddr(&a, c->name);
    c->fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    if (c->fd < 0) return -1;
    if (connect(c->fd, (struct sockaddr *)&a, al) < 0) { close(c->fd); c->fd = -1; return -1; }
    return 0;
}

int vr_cli_open(vr_cli_t *c, const char *name)
{
    memset(c, 0, sizeof *c);
    c->fd = -1; c->coid = -1;
    strncpy(c->name, name, sizeof c->name - 1);
    return cli_connect(c);
}

int vr_cli_call(vr_cli_t *c, const void *msg, size_t n, void *reply, size_t rn, int timeout_us)
{
    unsigned char junk[256];
    struct pollfd p;
    if (c->fd < 0) { if (cli_connect(c) < 0) return -1; c->reconnects++; }
    while (recv(c->fd, junk, sizeof junk, MSG_DONTWAIT) > 0) { }   /* stale late replies */
    c->sends++;
    if (send(c->fd, msg, n, MSG_NOSIGNAL) != (ssize_t)n) goto gone;
    p.fd = c->fd; p.events = POLLIN; p.revents = 0;
    int r = poll(&p, 1, (timeout_us + 999) / 1000);
    if (r == 0) { c->timeouts++; return 0; }
    if (r < 0) return 0;
    ssize_t got = recv(c->fd, reply, rn, 0);
    if (got == (ssize_t)rn) return 1;
    if (got > 0) return 0;
gone:
    close(c->fd); c->fd = -1;
    return -1;
}

void vr_cli_close(vr_cli_t *c)
{
    if (c->fd >= 0) close(c->fd);
    c->fd = -1;
}
#endif
