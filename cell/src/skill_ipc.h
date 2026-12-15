/* SPDX-License-Identifier: MIT
 * skill_ipc.h - vr_cell <-> vr_skill transport (qnx3 internal). QNX: native messages to "verra/skill/<name>";
 * Linux: UNIX datagrams to $VERRA_SKILL_DIR/<name>.sock (default /tmp/verra-skill-<name>.sock).
 */
#ifndef VR_SKILL_IPC_H
#define VR_SKILL_IPC_H
#include "../../common/verra_skill.h"
#include <stddef.h>

#define VSK_MAGIC 0x314B5356u        /* 'VSK1' */
#define VSK_MAX_PX (256 * 256)
#define VSK_TOOL3_MAGIC 0x54334C54u   /* v1.1 trailer after the frame: magic + vs_tool3_t */

typedef struct {
    uint32_t magic; int32_t sku, pass, w, h, ncand, nlog;
    float x0, y0, res, zfloor, zwall, tx0, ty0, tx1, ty1;
    vr_cand_t cand[VS_MAX_CANDS];
    vr_log_t  log[VS_LOG_N];
} vsk_req_t;                          /* followed by w*h floats */

typedef struct { uint32_t magic; int32_t status; float ms; int32_t pad; vr_plan_t plan; } vsk_rep_t;

typedef struct { int fd; char name[48]; char path[108]; char srv[108]; } vsk_cli_t;
/* client: 1 reply, 0 late (timeout), -1 no skill process / it died */
int  vsk_cli_open(vsk_cli_t *c, const char *name, int cell);
int  vsk_cli_call(vsk_cli_t *c, const vsk_req_t *rq, const float *z, vsk_rep_t *rp, int timeout_ms);
/* v1.1: the program's own tool (NULL = none) rides after the frame on the next calls */
void vsk_cli_set_tool3(const vs_tool3_t *t);
void vsk_cli_close(vsk_cli_t *c);
/* 1 if a runner for skill `name` is up right now (QNX: verra/skill/<name> attached; Linux: its socket exists) */
int  vsk_runner_up(const char *name);

/* server */
typedef struct { int fd; void *attach; char path[108]; long rcvid; char peer[108]; } vsk_srv_t;
int  vsk_srv_open(vsk_srv_t *s, const char *name);
int  vsk_srv_recv(vsk_srv_t *s, void *buf, size_t len);          /* bytes, or -1 */
int  vsk_srv_reply(vsk_srv_t *s, const vsk_rep_t *rp);
#endif
