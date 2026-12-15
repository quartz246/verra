/* SPDX-License-Identifier: MIT
 * ipc.h - cell <-> brain transport with the verra.h structs.
 * QNX: native message passing (name_open "verra/brain", MsgSend status -> reply cmd; server MsgReceive/MsgReply).
 * Linux: UNIX datagram sockets with the same structs; server socket path $VERRA_BRAIN_SOCK
 *        (default /tmp/verra-brain.sock); every client binds its own path and gets the reply there.
 */
#ifndef VR_IPC_H
#define VR_IPC_H
#include <stddef.h>
#include <stdint.h>

typedef struct {
    int fd;            /* Linux socket / QNX coid */
    char path[108];    /* Linux: our own socket path */
    char srv[80];      /* Linux: server path */
    uint64_t next_try_ns;
} vr_cli_t;

/* client: open lazily; xchg sends one message and waits up to timeout_ms for the reply.
 * returns 1 reply received, 0 no brain / timeout (the caller keeps running), -1 bad args */
int  vr_cli_open(vr_cli_t *c, const char *tag);
int  vr_cli_xchg(vr_cli_t *c, const void *msg, size_t len, void *reply, size_t rlen, int timeout_ms);
void vr_cli_close(vr_cli_t *c);

typedef struct {
    int fd; void *attach; char path[108];
} vr_srv_t;

typedef struct {
    long rcvid;                 /* QNX */
    char path[108];             /* Linux: sender's socket path */
    int  len;
} vr_peer_t;

#define VR_RX_DISCONNECT (-2)
int  vr_srv_open(vr_srv_t *s);
/* returns bytes received (>0), 0 timeout, VR_RX_DISCONNECT (QNX: a client died), -1 error */
int  vr_srv_recv(vr_srv_t *s, void *buf, size_t len, vr_peer_t *p, int timeout_ms);
int  vr_srv_reply(vr_srv_t *s, vr_peer_t *p, const void *msg, size_t len);
void vr_srv_close(vr_srv_t *s);

uint64_t vr_now_ns(void);
#endif
