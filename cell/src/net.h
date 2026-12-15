/* SPDX-License-Identifier: MIT
 * net.h - telemetry to the hub (UDP JSON, CONTRACT "Telemetry") and the TCP client of worldsim (world/PROTOCOL.md).
 */
#ifndef VR_NET_H
#define VR_NET_H
#include <stdint.h>
#include "grasp.h"

/* telemetry: host:port from $VERRA_HUB (default 127.0.0.1:9310) */
int  tele_open(void);
/* sends {"t":<now>,"src":"cell","k":"<kind>",<body>} ; body is the JSON members without braces */
void tele_send(const char *kind, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

/* world client: host:port from $VERRA_WORLD (default 127.0.0.1:9320); reconnects on demand */
typedef struct { int fd; char host[64]; int port; char line[256]; } world_t;
int  world_open(world_t *w);
/* request one line, get one reply line (into w->line). 0 ok, -1 world unreachable */
int  world_req(world_t *w, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
/* FRAME: fills f (allocates f->z if NULL or size changed). 0 ok */
int  world_frame(world_t *w, int cell, int tote, gr_frame_t *f);
void world_close(world_t *w);
#endif
