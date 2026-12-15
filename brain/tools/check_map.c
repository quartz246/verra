/* SPDX-License-Identifier: MIT
 * check_map - validate a Verra floor file the way vr_brain will load it.
 *   check_map <file.map> [--robots N] [--cells N]
 * exit 0 and "OK ..." if the brain would accept it; exit 1 and one readable reason if not.
 */
#include "../src/vr_plan.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static vr_map_t m;

int main(int argc, char **argv)
{
    int robots = 53, cells = 3;
    if (argc < 2) { fprintf(stderr, "usage: check_map <file.map> [--robots N] [--cells N]\n"); return 2; }
    for (int i = 2; i + 1 < argc; i += 2) {
        if (!strcmp(argv[i], "--robots")) robots = atoi(argv[i + 1]);
        else if (!strcmp(argv[i], "--cells")) cells = atoi(argv[i + 1]);
    }
    char err[256];
    if (map_load(&m, argv[1], cells, err, sizeof err) || map_validate(&m, robots, err, sizeof err)) {
        printf("REJECT %s: %s\n", argv[1], err);
        return 1;
    }
    printf("OK %s: '%s' %dx%d, %d cell positions (%d used), %d rack bays, %d pockets, walkway %d cells, outbound label '%s'\n",
           argv[1], m.name, m.w, m.h, m.ncellpos, cells, m.nslots, m.npockets, m.nwalk, m.outbound_label);
    return 0;
}
