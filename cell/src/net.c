/* SPDX-License-Identifier: MIT
 * net.c - see net.h
 */
#include "net.h"
#include "ipc.h"
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <errno.h>

static int tfd = -1; static struct sockaddr_in taddr;

static void hostport(const char *env, const char *def, char *host, size_t hl, int *port)
{
    const char *v = getenv(env); if (!v || !*v) v = def;
    const char *c = strrchr(v, ':');
    size_t n = c ? (size_t)(c - v) : strlen(v); if (n >= hl) n = hl - 1;
    memcpy(host, v, n); host[n] = 0;
    *port = c ? atoi(c + 1) : 0;
}

int tele_open(void)
{
    char h[64]; int p;
    hostport("VERRA_HUB", "127.0.0.1:9310", h, sizeof h, &p);
    tfd = socket(AF_INET, SOCK_DGRAM, 0);
    memset(&taddr, 0, sizeof taddr);
    taddr.sin_family = AF_INET; taddr.sin_port = htons((uint16_t)p);
    if (inet_pton(AF_INET, h, &taddr.sin_addr) != 1) { tfd = -1; return -1; }
    return tfd < 0 ? -1 : 0;
}

void tele_send(const char *kind, const char *fmt, ...)
{
    if (tfd < 0) return;
    char b[1400];
    int n = snprintf(b, sizeof b, "{\"t\":%llu,\"src\":\"cell\",\"k\":\"%s\",", (unsigned long long)vr_now_ns(), kind);
    va_list ap; va_start(ap, fmt);
    n += vsnprintf(b + n, sizeof b - (size_t)n - 2, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof b - 2) n = (int)sizeof b - 2;
    b[n++] = '}';
    sendto(tfd, b, (size_t)n, 0, (struct sockaddr *)&taddr, sizeof taddr);
}

int world_open(world_t *w)
{
    memset(w, 0, sizeof *w); w->fd = -1;
    hostport("VERRA_WORLD", "127.0.0.1:9320", w->host, sizeof w->host, &w->port);
    return 0;
}

static int wconnect(world_t *w)
{
    if (w->fd >= 0) return 0;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a; memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_port = htons((uint16_t)w->port);
    if (inet_pton(AF_INET, w->host, &a.sin_addr) != 1 || connect(fd, (struct sockaddr *)&a, sizeof a) < 0) { close(fd); return -1; }
    int one = 1; setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    w->fd = fd; return 0;
}

static int readline_fd(world_t *w)
{
    size_t n = 0;
    while (n < sizeof w->line - 1) {
        char ch; ssize_t r = read(w->fd, &ch, 1);
        if (r <= 0) { if (r < 0 && errno == EINTR) continue; return -1; }
        if (ch == '\n') break;
        w->line[n++] = ch;
    }
    w->line[n] = 0; return 0;
}

static int readall(int fd, void *p, size_t n)
{
    unsigned char *b = p;
    while (n) { ssize_t r = read(fd, b, n); if (r <= 0) { if (r < 0 && errno == EINTR) continue; return -1; } b += r; n -= (size_t)r; }
    return 0;
}

static int vreq(world_t *w, const char *fmt, va_list ap)
{
    char b[256]; int n = vsnprintf(b, sizeof b - 1, fmt, ap); b[n++] = '\n';
    for (int tries = 0; tries < 2; tries++) {
        if (wconnect(w) < 0) return -1;
        if (write(w->fd, b, (size_t)n) == n) return 0;
        close(w->fd); w->fd = -1;
    }
    return -1;
}

int world_req(world_t *w, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt); int r = vreq(w, fmt, ap); va_end(ap);
    if (r < 0 || readline_fd(w) < 0) { if (w->fd >= 0) close(w->fd); w->fd = -1; snprintf(w->line, sizeof w->line, "ERR world"); return -1; }
    return 0;
}

static int frame_req(world_t *w, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt); int r = vreq(w, fmt, ap); va_end(ap); return r;
}

int world_frame(world_t *w, int cell, int tote, gr_frame_t *f)
{
    if (frame_req(w, "FRAME %d %d", cell, tote) < 0 || readline_fd(w) < 0) goto bad;
    int W, H; float x0, y0, res, zf; long nb;
    if (sscanf(w->line, "FRAME %d %d %f %f %f %f %ld", &W, &H, &x0, &y0, &res, &zf, &nb) != 7 || nb != (long)W * H * 4) goto bad;
    if (!f->z || f->w * f->h != W * H) { free(f->z); f->z = malloc(sizeof(float) * (size_t)W * H); }
    f->w = W; f->h = H; f->x0 = x0; f->y0 = y0; f->res = res; f->zfloor = zf;
    if (readall(w->fd, f->z, (size_t)nb) < 0) goto bad;   /* little-endian float32 on both x86_64 and aarch64le */
    return 0;
bad:
    if (w->fd >= 0) close(w->fd);
    w->fd = -1; return -1;
}

void world_close(world_t *w) { if (w->fd >= 0) close(w->fd); w->fd = -1; }
