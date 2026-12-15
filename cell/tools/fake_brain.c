/* SPDX-License-Identifier: MIT
 * fake_brain - development stand-in for vr_brain, for the cells only (same IPC and structs as vr_brain).
 * Feeds PICK tasks to every cell that asks, forever (or --picks N), acknowledges DONE_OK, sends TO_MANUAL after
 * a DONE_FAIL (ladder layer 4), and forwards help answers that arrive as UDP JSON commands on --cmd PORT
 * ({"cmd":"help_answer","req":id,"x":m,"y":m,"by":"scripted"}, the same command the real brain takes).
 * Prints per-layer counts. Not part of the product: the real brain is qnx2's vr_brain.
 *
 *   fake_brain [--picks N] [--totes A-B] [--cmd PORT] [--seed S] [--report N]
 */
#include "../../common/verra.h"
#include "../src/ipc.h"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static unsigned char counted[1 << 20];

typedef struct { int seen, task, state, help_req, have_answer, slot; float hx, hy; uint32_t asked; } cellst_t;

int main(int argc, char **argv)
{
    char skill[24] = "";   /* v1.9: put into cmd.skill on PICK (e.g. shaft_v3, tool:fingers) */
    long picks = -1; int tote_a = 1000, tote_b = 1191, cmd_port = 0, report = 50; unsigned seed = 1;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--picks") && i + 1 < argc) picks = atol(argv[++i]);
        else if (!strcmp(argv[i], "--totes") && i + 1 < argc) sscanf(argv[++i], "%d-%d", &tote_a, &tote_b);
        else if (!strcmp(argv[i], "--cmd") && i + 1 < argc) cmd_port = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--seed") && i + 1 < argc) seed = (unsigned)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--report") && i + 1 < argc) report = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--skill") && i + 1 < argc) snprintf(skill, sizeof skill, "%s", argv[++i]);
        else { fprintf(stderr, "usage: fake_brain [--picks N] [--totes A-B] [--cmd PORT] [--seed S] [--report N]\n"); return 2; }
    }
    srand(seed);
    vr_srv_t s; if (vr_srv_open(&s) < 0) { perror("fake_brain: ipc"); return 1; }
    int cfd = -1;
    if (cmd_port) {
        cfd = socket(AF_INET, SOCK_DGRAM, 0);
        struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((uint16_t)cmd_port) };
        a.sin_addr.s_addr = htonl(INADDR_ANY);   /* in a QEMU guest the forwarded port arrives on the guest NIC */
        if (bind(cfd, (struct sockaddr *)&a, sizeof a) < 0) { perror("fake_brain: cmd port"); return 1; }
    }
    cellst_t C[VR_MAX_CELLS]; memset(C, 0, sizeof C);
    int next_task = 1; long done = 0, ok = 0, layer[5] = {0}, help_asked = 0, help_answered = 0, issued = 0;
    printf("fake_brain up (cells only, NOT the product brain); totes %d-%d, picks %ld\n", tote_a, tote_b, picks);
    fflush(stdout);
    for (;;) {
        /* help answers from the operator (scripted tool or a person) */
        if (cfd >= 0) {
            char b[512]; ssize_t n;
            while ((n = recv(cfd, b, sizeof b - 1, MSG_DONTWAIT)) > 0) {
                b[n] = 0;
                if (!strstr(b, "\"help_answer\"")) continue;
                char *r = strstr(b, "\"req\""), *x = strstr(b, "\"x\""), *y = strstr(b, "\"y\"");
                if (!r || !x || !y) continue;
                long req = atol(strchr(r, ':') + 1); float hx = (float)atof(strchr(x, ':') + 1), hy = (float)atof(strchr(y, ':') + 1);
                for (int c = 0; c < VR_MAX_CELLS; c++)
                    if (C[c].state == VR_C_NEED_HELP && C[c].help_req == req) { C[c].have_answer = 1; C[c].hx = hx; C[c].hy = hy; help_answered++; }
            }
        }
        union { vr_cell_status_t c; vr_robot_status_t r; unsigned char raw[256]; } m;
        vr_peer_t p;
        int n = vr_srv_recv(&s, &m, sizeof m, &p, 50);
        if (n <= 0) continue;
        if (n != (int)sizeof(vr_cell_status_t) || m.c.magic != VR_MAGIC_CELL || m.c.cell < 0 || m.c.cell >= VR_MAX_CELLS) continue;
        vr_cell_status_t *cs = &m.c; cellst_t *k = &C[cs->cell];
        vr_cell_cmd_t cmd; memset(&cmd, 0, sizeof cmd); cmd.magic = VR_MAGIC_CMD; cmd.task = cs->task;
        if (!k->seen) { k->seen = 1; printf("cell %d connected\n", cs->cell); fflush(stdout); }
        if (cs->state == VR_C_IDLE) {
            if (picks < 0 || issued < picks) {
                cmd.action = VR_A_PICK; cmd.task = next_task++;
                {   /* a tote is at one cell at a time: cell c draws from its own share of the tote range */
                    int span = (tote_b - tote_a + 1) / VR_MAX_CELLS; if (span < 1) span = 1;
                    cmd.stock_tote = tote_a + (cs->cell * span + rand() % span) % (tote_b - tote_a + 1);
                }
                cmd.order_tote = 5000 + cs->cell; cmd.slot = k->slot; k->slot = (k->slot + 1) % 6;
                memcpy(cmd.skill, skill, sizeof cmd.skill);
                issued++;
            }
        } else if (cs->state == VR_C_DONE_OK || cs->state == VR_C_DONE_FAIL) {
            if (cs->task > 0 && cs->task < (1 << 20) && !counted[cs->task]) {   /* count each task once */
                counted[cs->task] = 1;
                done++; if (cs->state == VR_C_DONE_OK) ok++;
                if (cs->layer >= 1 && cs->layer <= 4) layer[cs->layer]++;
                if (report && done % report == 0) {
                    printf("done=%ld ok=%ld L1=%ld L2=%ld L3=%ld L4=%ld help_asked=%ld answered=%ld\n",
                           done, ok, layer[1], layer[2], layer[3], layer[4], help_asked, help_answered);
                    fflush(stdout);
                }
            }
            cmd.action = cs->state == VR_C_DONE_OK ? VR_A_NONE : VR_A_TO_MANUAL;
        } else if (cs->state == VR_C_NEED_HELP) {
            if (k->help_req != cs->help_req) { k->help_req = cs->help_req; k->have_answer = 0; help_asked++; }
            if (k->have_answer) { cmd.action = VR_A_HELP_ANSWER; cmd.help_x = k->hx; cmd.help_y = k->hy; k->have_answer = 0; }
        }
        k->task = cs->task; k->state = cs->state;
        vr_srv_reply(&s, &p, &cmd, sizeof cmd);
        if (picks >= 0 && done >= picks) {
            printf("FINAL done=%ld ok=%ld L1=%ld L2=%ld L3=%ld L4=%ld help_asked=%ld answered=%ld\n",
                   done, ok, layer[1], layer[2], layer[3], layer[4], help_asked, help_answered);
            fflush(stdout);
            /* tell every cell to quit as it next calls */
            for (int q = 0; q < 40; q++) {
                int r = vr_srv_recv(&s, &m, sizeof m, &p, 100);
                if (r > 0) { memset(&cmd, 0, sizeof cmd); cmd.magic = VR_MAGIC_CMD; cmd.action = VR_A_QUIT; vr_srv_reply(&s, &p, &cmd, sizeof cmd); }
            }
            break;
        }
    }
    vr_srv_close(&s);
    return 0;
}
