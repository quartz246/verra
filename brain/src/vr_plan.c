/* SPDX-License-Identifier: MIT
 * vr_plan.c - floor map generator, reservation table, space-time A*. See vr_plan.h.
 */
#include "vr_plan.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static const int DX[9] = {0, 1, 0, 0, -1, 0, 0, 0, 0};
static const int DY[9] = {0, 0, 1, 0, 0, 0, 0, 0, -1};

static int step(const vr_map_t *m, int c, int d)
{
    int x = c % m->w + DX[d], y = c / m->w + DY[d];
    if (x < 0 || y < 0 || x >= m->w || y >= m->h) return -1;
    return y * m->w + x;
}

static int is_hr(int y, const int *hr, int nhr) { for (int i = 0; i < nhr; i++) if (hr[i] == y) return i; return -1; }

/* Built-in layout (legacy; floors now come from files):
 *   x 1..xr0-4   storage: one-way vertical roads every 3 columns, 2 rack columns between
 *   x xr0-2      fence (W) between storage and the walkway, open at the cross roads
 *   x xr0-1      walkway H, the human walks it end to end; robots cross it only at cross roads
 *   x xr0..W-7   parking pockets (K) between one-way roads; W-8/W-7 are a road pair with lateral moves
 *   x W-6..W-2   lanes: queue, queue, dock (C/M/X) on the top row, exit row below with the
 *                order-tote access cell; order stand O and arm base (W) at the wall
 *   horizontal roads at rows 1, H/3, 2H/3, H-2, alternating direction.  All roads one-way:
 *   no head-on meetings, so a parked robot can only hold up traffic behind it, never deadlock a pair. */
void map_build(vr_map_t *m, int w, int h, int ncells)
{
    memset(m, 0, sizeof *m);
    if (w > MAP_MAXW) w = MAP_MAXW;
    if (h > MAP_MAXH) h = MAP_MAXH;
    if (ncells < 1) ncells = 1;
    if (ncells > 8) ncells = 8;
    m->w = w; m->h = h; m->ncells = ncells;
    memset(m->g, 'W', (size_t)(w * h));
    int xr0 = w - 20;                     /* first right-region road */
    int xlane = w - 7;                    /* southbound road the lanes hang off */
    int hr[4] = {1, h / 3, (2 * h) / 3, h - 2};
    int nhr = 4;
    /* vertical roads */
    int vr[64], vdir[64], nvr = 0;
    for (int x = 1, k = 0; x <= xr0 - 4; x += 3, k++) { vr[nvr] = x; vdir[nvr++] = (k % 2 == 0) ? D_N : D_S; }
    int rr[6] = {xr0, xr0 + 3, xr0 + 6, xr0 + 9, xr0 + 12, xr0 + 13};
    for (int i = 0; i < 6; i++) { vr[nvr] = rr[i]; vdir[nvr++] = (i % 2 == 0) ? D_N : D_S; }
#define C(x, y) ((y) * w + (x))
    for (int i = 0; i < nvr; i++)
        for (int y = 1; y <= h - 2; y++) {
            m->g[C(vr[i], y)] = '.';
            int d = vdir[i];
            if ((d == D_N && y < h - 2) || (d == D_S && y > 1)) m->dirs[C(vr[i], y)] |= (uint8_t)d;
        }
    for (int j = 0; j < nhr; j++) {
        int d = (j % 2 == 0) ? D_W : D_E;
        for (int x = 1; x <= xlane; x++) {
            m->g[C(x, hr[j])] = '.';
            if ((d == D_E && x < xlane) || (d == D_W && x > 1)) m->dirs[C(x, hr[j])] |= (uint8_t)d;
        }
    }
    /* racks */
    m->nslots = 0;
    for (int x = 2; x <= xr0 - 3; x++) {
        int isroad = 0;
        for (int i = 0; i < nvr; i++) if (vr[i] == x) isroad = 1;
        if (isroad) continue;
        int acc = -1;
        for (int i = 0; i < nvr; i++) if (vr[i] == x - 1) acc = x - 1;
        if (acc < 0) for (int i = 0; i < nvr; i++) if (vr[i] == x + 1) acc = x + 1;
        if (acc < 0) continue;
        int din = acc < x ? D_E : D_W, dout = acc < x ? D_W : D_E;
        for (int y = 2; y <= h - 3; y++) {
            if (is_hr(y, hr, nhr) >= 0) continue;
            m->g[C(x, y)] = '#';
            /* the robot docks into the rack bay to take or return the tote: a dead end off the road,
             * so a loading robot never stands on the one-way road */
            m->dirs[C(acc, y)] |= (uint8_t)din;
            m->dirs[C(x, y)] |= (uint8_t)dout;
            m->slots[m->nslots] = C(x, y);
            m->slot_acc[m->nslots++] = C(x, y);
        }
    }
    /* walkway */
    m->nwalk = 0;
    for (int y = 2; y <= h - 3; y++) {
        if (is_hr(y, hr, nhr) < 0) m->g[C(xr0 - 1, y)] = 'H';
        m->walk[m->nwalk++] = C(xr0 - 1, y);
    }
    /* pockets */
    m->npockets = 0;
    for (int x = xr0 + 1; x < xr0 + 12; x++) {
        int isroad = 0;
        for (int i = 0; i < 6; i++) if (rr[i] == x) isroad = 1;
        if (isroad) continue;
        int road = -1, dir_in = 0, dir_out = 0;
        for (int i = 0; i < 6; i++) if (rr[i] == x - 1) { road = x - 1; dir_in = D_E; dir_out = D_W; }
        if (road < 0) for (int i = 0; i < 6; i++) if (rr[i] == x + 1) { road = x + 1; dir_in = D_W; dir_out = D_E; }
        if (road < 0) continue;
        for (int y = 2; y <= h - 3; y++) {
            if (is_hr(y, hr, nhr) >= 0) continue;
            m->g[C(x, y)] = 'K';
            m->dirs[C(road, y)] |= (uint8_t)dir_in;
            m->dirs[C(x, y)] |= (uint8_t)dir_out;
            m->pockets[m->npockets++] = C(x, y);
        }
    }
    /* lateral moves between the last road pair */
    for (int y = 2; y <= h - 3; y++) { m->dirs[C(xlane - 1, y)] |= D_E; m->dirs[C(xlane, y)] |= D_W; }
    /* lanes: cells first, then manual, then outbound */
    int nl = ncells + 2;
    for (int l = 0; l < nl; l++) {
        int y = h - 4 - 3 * l;
        if (y - 1 < 2) break;
        int q0 = C(xlane + 1, y), q1 = C(xlane + 2, y), dock = C(xlane + 3, y);
        int oacc = C(xlane + 3, y - 1), o1 = C(xlane + 2, y - 1), o0 = C(xlane + 1, y - 1);
        m->g[q0] = m->g[q1] = '.';
        m->g[oacc] = m->g[o1] = m->g[o0] = '.';
        m->dirs[C(xlane, y)] |= D_E;
        m->dirs[q0] |= D_E; m->dirs[q1] |= D_E; m->dirs[dock] |= D_S;
        m->dirs[oacc] |= D_W; m->dirs[o1] |= D_W; m->dirs[o0] |= D_W;
        m->svc[C(xlane, y - 1)] |= D_E; m->svc[o0] |= D_E; m->svc[o1] |= D_E;
        if (l < ncells) {
            m->g[dock] = 'C';
            m->g[C(xlane + 4, y - 1)] = 'O';
            m->cell[l].dock = dock; m->cell[l].oacc = oacc; m->cell[l].ostand = C(xlane + 4, y - 1);
            m->cell[l].base = C(xlane + 5, y); m->cell[l].q[0] = q0; m->cell[l].q[1] = q1;
            m->cell[l].lane_in = C(xlane, y);
        } else if (l == ncells) {
            m->g[dock] = 'M'; m->manual.dock = dock; m->manual.q[0] = q0; m->manual.q[1] = q1;
        } else {
            m->g[dock] = 'X'; m->outbound.dock = dock; m->outbound.q[0] = q0; m->outbound.q[1] = q1;
        }
    }
#undef C
}

/* ------------------------------------------------------------ floor files */
static int is_road(char c) { return c == '>' || c == '<' || c == '^' || c == 'v' || (c >= 'a' && c <= 'd'); }
static int is_dock(char c) { return c == 'C' || c == 'O' || c == 'M' || c == 'X' || c == 'E' || c == 'R'; }
static int is_bay(char c) { return c == '#' || c == 'K'; }
static uint8_t road_dirs(char c)
{
    switch (c) {
    case '>': return D_E; case '<': return D_W; case '^': return D_N; case 'v': return D_S;
    case 'a': return D_E | D_N; case 'b': return D_E | D_S; case 'c': return D_W | D_N; case 'd': return D_W | D_S;
    }
    return 0;
}
static int opp(int d) { return d == D_E ? D_W : d == D_W ? D_E : d == D_N ? D_S : D_N; }

/* the up-to-LANE_Q lane cells behind a dock, q[LANE_Q-1] next to the dock; missing ones are -1 */
static void lane_behind(const vr_map_t *m, int dock, int *q)
{
    int cur = dock;
    for (int k = 0; k < LANE_Q; k++) q[k] = -1;
    for (int k = LANE_Q - 1; k >= 0; k--) {
        int found = -1;
        for (int d = 1; d <= 8; d <<= 1) {
            int p = step(m, cur, d);
            if (p >= 0 && is_road(m->g[p]) && (m->dirs[p] & opp(d))) { found = p; break; }
        }
        if (found < 0) break;
        q[k] = found; cur = found;
    }
}

int map_load(vr_map_t *m, const char *path, int ncells, char *err, int errn)
{
    FILE *f = fopen(path, "r");
    if (!f) { snprintf(err, (size_t)errn, "cannot open floor file %s", path); return -1; }
    memset(m, 0, sizeof *m);
    char line[1024];
    int w = 0, h = 0, row = -1, cellmeta[8][6], ncm = 0, exc[2] = {-1, -1}, out[2] = {-1, -1}, lineno = 0;
    int walk[256], nwalkpts = 0, outs[4][2], nouts = 0, emp[2] = { -1, -1 }, rcv[2][2] = { { -1, -1 }, { -1, -1 } }, nrcv = 0, rv[2];
    snprintf(m->outbound_label, sizeof m->outbound_label, "outbound");
    while (fgets(line, sizeof line, f)) {
        lineno++;
        size_t L = strlen(line);
        while (L && (line[L - 1] == '\n' || line[L - 1] == '\r')) line[--L] = 0;
        if (row >= 0) {
            if (row >= h) break;
            if ((int)L != w) { fclose(f); snprintf(err, (size_t)errn, "line %d: grid row has %zu chars, size says %d", lineno, L, w); return -1; }
            int y = h - 1 - row;
            for (int x = 0; x < w; x++) {
                char c = line[x];
                if (!strchr("WH#KCOMXER><^vabcd", c)) { fclose(f); snprintf(err, (size_t)errn, "line %d col %d: unknown grid char '%c'", lineno, x, c); return -1; }
                m->g[y * w + x] = c;
            }
            row++;
            continue;
        }
        if (line[0] == '#' || L == 0) continue;
        if (!strncmp(line, "name ", 5)) snprintf(m->name, sizeof m->name, "%.31s", line + 5);
        else if (sscanf(line, "size %d %d", &w, &h) == 2) {
            if (w < 8 || h < 8 || w > MAP_MAXW || h > MAP_MAXH) { fclose(f); snprintf(err, (size_t)errn, "size %dx%d outside 8x8..%dx%d", w, h, MAP_MAXW, MAP_MAXH); return -1; }
        } else if (!strncmp(line, "cell ", 5)) {
            int id, a[6];
            if (sscanf(line, "cell %d bin %d %d order %d %d base %d %d", &id, &a[0], &a[1], &a[2], &a[3], &a[4], &a[5]) != 7 || id != ncm || ncm >= 8) {
                fclose(f); snprintf(err, (size_t)errn, "line %d: expected 'cell %d bin x y order x y base x y'", lineno, ncm); return -1;
            }
            memcpy(cellmeta[ncm++], a, sizeof a);
        } else if (sscanf(line, "exceptions %d %d", &exc[0], &exc[1]) == 2) {
        } else if (sscanf(line, "outbound %d %d", &out[0], &out[1]) == 2) {
            if (nouts < 4) { outs[nouts][0] = out[0]; outs[nouts][1] = out[1]; nouts++; }
        } else if (sscanf(line, "receiving %d %d", &rv[0], &rv[1]) == 2) {
            if (nrcv < 2) { rcv[nrcv][0] = rv[0]; rcv[nrcv][1] = rv[1]; nrcv++; }
        } else if (sscanf(line, "empties %d %d", &emp[0], &emp[1]) == 2) {
        } else if (!strncmp(line, "outbound_label ", 15)) snprintf(m->outbound_label, sizeof m->outbound_label, "%.31s", line + 15);
        else if (!strncmp(line, "zone ", 5)) {
            /* zone <name, spaces allowed> x0 y0 x1 y1 : the last four numbers are the box */
            int v[4], nv = 0; char *e = line + L;
            while (nv < 4 && e > line + 5) {
                while (e > line + 5 && e[-1] == ' ') e--;
                char *b2 = e; while (b2 > line + 5 && b2[-1] != ' ') b2--;
                v[3 - nv++] = atoi(b2); e = b2;
            }
            while (e > line + 5 && e[-1] == ' ') e--;
            if (nv == 4 && m->nzones < 8) {
                int nl = (int)(e - (line + 5)); if (nl > 23) nl = 23;
                memcpy(m->zones[m->nzones].name, line + 5, (size_t)nl); m->zones[m->nzones].name[nl] = 0;
                m->zones[m->nzones].x0 = v[0]; m->zones[m->nzones].y0 = v[1]; m->zones[m->nzones].x1 = v[2]; m->zones[m->nzones].y1 = v[3];
                m->nzones++;
            }
        } else if (!strncmp(line, "walk ", 5)) {
            char *p = line + 5, *e;
            while (nwalkpts < 256) { long v = strtol(p, &e, 10); if (e == p) break; walk[nwalkpts++] = (int)v; p = e; }
        } else if (!strcmp(line, "grid")) {
            if (!w || !h) { fclose(f); snprintf(err, (size_t)errn, "line %d: 'grid' before 'size'", lineno); return -1; }
            row = 0;
        } else { fclose(f); snprintf(err, (size_t)errn, "line %d: unknown key: %.40s", lineno, line); return -1; }
    }
    fclose(f);
    if (row != h) { snprintf(err, (size_t)errn, "grid has %d rows, size says %d", row < 0 ? 0 : row, h); return -1; }
    m->w = w; m->h = h;
    int n = w * h;
    /* moves */
    for (int c = 0; c < n; c++) {
        char ch = m->g[c];
        if (is_road(ch)) {
            uint8_t d = road_dirs(ch), ok = 0;
            for (int b = 1; b <= 8; b <<= 1) {
                if (!(d & b)) continue;
                int t = step(m, c, b);
                /* never into a road cell that flows back at us (head-on) */
                if (t >= 0 && (is_dock(m->g[t]) || (is_road(m->g[t]) && !(road_dirs(m->g[t]) & opp(b))))) ok |= (uint8_t)b;
            }
            m->dirs[c] = ok;
        }
    }
    for (int c = 0; c < n; c++) {
        char ch = m->g[c];
        if (is_bay(ch)) {
            /* a rack slot or pocket is a dead end with ONE way in and out (contract v2.1): the robot drives in
             * straight and backs out straight, so it never turns under the shelf. The side aisle is preferred;
             * a slot with none uses the cross aisle. */
            int best = -1;
            for (int b = 1; b <= 8; b <<= 1) {
                int t = step(m, c, b);
                if (t < 0 || !is_road(m->g[t])) continue;
                if (DY[b] == 0) { best = b; break; }       /* side aisle */
                if (best < 0) best = b;
            }
            if (best > 0) { int t = step(m, c, best); m->dirs[c] |= (uint8_t)best; m->dirs[t] |= (uint8_t)opp(best); }
        } else if (is_dock(ch)) {
            for (int b = 1; b <= 8; b <<= 1) {
                int t = step(m, c, b);
                if (t >= 0 && is_road(m->g[t]) && !(m->dirs[t] & opp(b))) m->dirs[c] |= (uint8_t)b;
            }
        }
    }
    /* racks, pockets */
    for (int c = 0; c < n; c++) {
        if (m->g[c] == '#' && m->nslots < MAP_MAXC / 2) { m->slots[m->nslots] = c; m->slot_acc[m->nslots++] = c; }
        if (m->g[c] == 'K' && m->npockets < MAP_MAXC / 4) m->pockets[m->npockets++] = c;
    }
    /* cells */
    m->ncellpos = ncm;
    if (ncells > ncm) { snprintf(err, (size_t)errn, "%d cells asked, floor has %d cell positions", ncells, ncm); return -1; }
    m->ncells = ncells;
#define CI(x, y) ((y) * w + (x))
    for (int k = 0; k < ncm; k++) {
        int *a = cellmeta[k];
        for (int j = 0; j < 6; j += 2) if (a[j] < 0 || a[j] >= w || a[j + 1] < 0 || a[j + 1] >= h) { snprintf(err, (size_t)errn, "cell %d: position %d,%d off the floor", k, a[j], a[j + 1]); return -1; }
        if (m->g[CI(a[0], a[1])] != 'C') { snprintf(err, (size_t)errn, "cell %d: bin dock %d,%d is '%c', expected 'C'", k, a[0], a[1], m->g[CI(a[0], a[1])]); return -1; }
        if (m->g[CI(a[2], a[3])] != 'O') { snprintf(err, (size_t)errn, "cell %d: order dock %d,%d is '%c', expected 'O'", k, a[2], a[3], m->g[CI(a[2], a[3])]); return -1; }
        m->cell[k].dock = CI(a[0], a[1]); m->cell[k].odock = CI(a[2], a[3]); m->cell[k].ostand = m->cell[k].odock;
        m->cell[k].oacc = m->cell[k].odock; m->cell[k].base = CI(a[4], a[5]);
        lane_behind(m, m->cell[k].dock, m->cell[k].q);
        lane_behind(m, m->cell[k].odock, m->cell[k].oq);
        m->cell[k].lane_in = m->cell[k].dock;
        for (int j = 0; j < LANE_Q; j++) if (m->cell[k].q[j] >= 0) { m->cell[k].lane_in = m->cell[k].q[j]; break; }
    }
    if (exc[0] < 0 || m->g[CI(exc[0], exc[1])] != 'M') { snprintf(err, (size_t)errn, "'exceptions x y' missing or not on an 'M' dock"); return -1; }
    if (nouts == 0) { snprintf(err, (size_t)errn, "'outbound x y' missing"); return -1; }
    m->nouts = nouts;
    for (int k = 0; k < nouts; k++) {
        if (m->g[CI(outs[k][0], outs[k][1])] != 'X') { snprintf(err, (size_t)errn, "'outbound %d %d' is not on an 'X' dock", outs[k][0], outs[k][1]); return -1; }
        m->outs[k].dock = CI(outs[k][0], outs[k][1]); lane_behind(m, m->outs[k].dock, m->outs[k].q);
    }
    out[0] = outs[0][0]; out[1] = outs[0][1];
    m->has_empties = 0;
    if (emp[0] >= 0) {
        if (emp[0] >= w || emp[1] < 0 || emp[1] >= h || m->g[CI(emp[0], emp[1])] != 'E') { snprintf(err, (size_t)errn, "'empties %d %d' is not on an 'E' dock", emp[0], emp[1]); return -1; }
        m->empties.dock = CI(emp[0], emp[1]); lane_behind(m, m->empties.dock, m->empties.q); m->has_empties = 1;
    }
    m->has_receiving = 0; m->nreceiving = 0;
    for (int k = 0; k < nrcv; k++) {
        if (rcv[k][0] < 0 || rcv[k][0] >= w || rcv[k][1] < 0 || rcv[k][1] >= h || m->g[CI(rcv[k][0], rcv[k][1])] != 'R') { snprintf(err, (size_t)errn, "'receiving %d %d' is not on an 'R' dock", rcv[k][0], rcv[k][1]); return -1; }
        m->receivings[k].dock = CI(rcv[k][0], rcv[k][1]); lane_behind(m, m->receivings[k].dock, m->receivings[k].q); m->nreceiving = k + 1; m->has_receiving = 1;
    }
    if (m->has_receiving) m->receiving = m->receivings[0];
    m->manual.dock = CI(exc[0], exc[1]); lane_behind(m, m->manual.dock, m->manual.q);
    m->outbound.dock = CI(out[0], out[1]); lane_behind(m, m->outbound.dock, m->outbound.q);
    /* walkway: polyline of axis-aligned segments */
    m->nwalk = 0;
    for (int i = 0; i + 3 < nwalkpts; i += 2) {
        int x0 = walk[i], y0 = walk[i + 1], x1 = walk[i + 2], y1 = walk[i + 3];
        if (x0 != x1 && y0 != y1) { snprintf(err, (size_t)errn, "walk segment %d,%d -> %d,%d is not straight", x0, y0, x1, y1); return -1; }
        int dx = (x1 > x0) - (x1 < x0), dy = (y1 > y0) - (y1 < y0), x = x0, y = y0;
        for (;;) {
            if (x < 0 || y < 0 || x >= w || y >= h) { snprintf(err, (size_t)errn, "walk point %d,%d off the floor", x, y); return -1; }
            if (m->nwalk == 0 || m->walk[m->nwalk - 1] != CI(x, y)) { if (m->nwalk < MAP_MAXH * 2) m->walk[m->nwalk++] = CI(x, y); }
            if (x == x1 && y == y1) break;
            x += dx; y += dy;
        }
    }
#undef CI
    return 0;
}

int map_validate(const vr_map_t *m, int robots, char *err, int errn)
{
    char e2[200];
    if (map_check(m, e2, sizeof e2)) { snprintf(err, (size_t)errn, "roads: %s - every road cell must be reachable from every other one", e2); return -1; }
    for (int k = 0; k < m->ncells; k++) {
        if (m->cell[k].q[LANE_Q - 2] < 0 || m->cell[k].q[LANE_Q - 1] < 0) { snprintf(err, (size_t)errn, "cell %d: bin dock needs 2 lane cells pointing into it", k); return -1; }
        if (m->cell[k].oq[LANE_Q - 2] < 0 || m->cell[k].oq[LANE_Q - 1] < 0) { snprintf(err, (size_t)errn, "cell %d: order dock needs 2 lane cells pointing into it", k); return -1; }
        if (!m->dirs[m->cell[k].dock] || !m->dirs[m->cell[k].odock]) { snprintf(err, (size_t)errn, "cell %d: a dock has no way out", k); return -1; }
    }
    if (m->manual.q[LANE_Q - 2] < 0 || m->manual.q[LANE_Q - 1] < 0) { snprintf(err, (size_t)errn, "exceptions dock needs 2 lane cells pointing into it"); return -1; }
    for (int k = 0; k < m->nouts; k++)
        if (m->outs[k].q[LANE_Q - 2] < 0 || m->outs[k].q[LANE_Q - 1] < 0) { snprintf(err, (size_t)errn, "outbound dock %d needs 2 lane cells pointing into it", k); return -1; }
    if (m->has_empties && (m->empties.q[LANE_Q - 2] < 0 || m->empties.q[LANE_Q - 1] < 0)) { snprintf(err, (size_t)errn, "empties dock needs 2 lane cells pointing into it"); return -1; }
    if (m->npockets < robots) { snprintf(err, (size_t)errn, "%d parking pockets (K) for %d robots: every robot needs one", m->npockets, robots); return -1; }
    if (m->nslots < 48) { snprintf(err, (size_t)errn, "only %d rack bays (#): need at least 48 (2 totes per SKU)", m->nslots); return -1; }
    int vroads = 0;
    for (int x = 0; x < m->w; x++) { int run = 0; for (int y = 0; y < m->h; y++) { char c = m->g[y * m->w + x]; if (c == '^' || c == 'v' || (c >= 'a' && c <= 'd')) run++; } if (run >= m->h / 2) vroads++; }
    if (vroads < 4) { snprintf(err, (size_t)errn, "only %d long aisles (vertical roads): need at least 4", vroads); return -1; }
    if (m->nwalk < 2) { snprintf(err, (size_t)errn, "no walkway: add 'walk x0 y0 x1 y1'"); return -1; }
    for (int i = 0; i < m->nwalk; i++) { char c = m->g[m->walk[i]]; if (c == 'W' || is_bay(c) || is_dock(c)) { snprintf(err, (size_t)errn, "walkway passes through '%c' at %d,%d", c, m->walk[i] % m->w, m->walk[i] / m->w); return -1; } }
    return 0;
}

int map_cell_at(const vr_map_t *m, float x, float y)
{
    int i = (int)(x / VR_CELL_M), j = (int)(y / VR_CELL_M);
    if (i < 0) i = 0;
    if (j < 0) j = 0;
    if (i >= m->w) i = m->w - 1;
    if (j >= m->h) j = m->h - 1;
    return j * m->w + i;
}

int map_check(const vr_map_t *m, char *err, int errn)
{
    int n = m->w * m->h, start = -1;
    static int q[MAP_MAXC];
    static uint8_t seen[2][MAP_MAXC];
    for (int c = 0; c < n; c++) if (m->dirs[c]) { start = c; break; }
    if (start < 0) { snprintf(err, (size_t)errn, "no roads"); return -1; }
    for (int pass = 0; pass < 2; pass++) {
        memset(seen[pass], 0, (size_t)n);
        int qh = 0, qt = 0;
        q[qt++] = start; seen[pass][start] = 1;
        while (qh < qt) {
            int c = q[qh++];
            for (int d = 1; d <= 8; d <<= 1) {
                if (pass == 0) {
                    if (!(m->dirs[c] & d)) continue;
                    int nn = step(m, c, d);
                    if (nn >= 0 && !seen[0][nn]) { seen[0][nn] = 1; q[qt++] = nn; }
                } else {
                    int p = step(m, c, d);       /* p -> c needs the opposite direction in p */
                    int back = (d == D_E) ? D_W : (d == D_W) ? D_E : (d == D_N) ? D_S : D_N;
                    if (p >= 0 && (m->dirs[p] & back) && !seen[1][p]) { seen[1][p] = 1; q[qt++] = p; }
                }
            }
        }
    }
    for (int c = 0; c < n; c++)
        if (m->dirs[c] && (!seen[0][c] || !seen[1][c])) {
            snprintf(err, (size_t)errn, "cell %d,%d not strongly connected (fwd %d rev %d)", c % m->w, c / m->w,
                     seen[0][c], seen[1][c]);
            return -1;
        }
    return 0;
}

/* ------------------------------------------------------------ reservations */
int res_init(vr_res_t *r, int ncells)
{
    r->nc = ncells;
    r->rt = malloc(sizeof(int32_t) * (size_t)RES_HZ * (size_t)ncells);
    r->ro = malloc(sizeof(int16_t) * (size_t)RES_HZ * (size_t)ncells);
    if (!r->rt || !r->ro) return -1;
    for (size_t i = 0; i < (size_t)RES_HZ * (size_t)ncells; i++) { r->rt[i] = -1; r->ro[i] = -1; }
    for (int c = 0; c < MAP_MAXC; c++) { r->park_owner[c] = -1; r->park_from[c] = 0; }
    memset(r->zone, 0, sizeof r->zone);
    return 0;
}

static inline size_t ridx(const vr_res_t *r, int c, int64_t t) { return (size_t)(t % RES_HZ) * (size_t)r->nc + (size_t)c; }

int res_free(const vr_res_t *r, int c, int64_t t, int self)
{
    size_t i = ridx(r, c, t);
    if (r->rt[i] == (int32_t)t && r->ro[i] != self) return 0;
    if (r->park_owner[c] >= 0 && r->park_owner[c] != self && t >= r->park_from[c]) return 0;
    return 1;
}

static void res_set(vr_res_t *r, int c, int64_t t, int self)
{
    size_t i = ridx(r, c, t);
    r->rt[i] = (int32_t)t; r->ro[i] = (int16_t)self;
}

void res_park(vr_res_t *r, int c, int64_t from, int self) { r->park_owner[c] = (int16_t)self; r->park_from[c] = from; }
void res_unpark(vr_res_t *r, int c, int self) { if (r->park_owner[c] == self) r->park_owner[c] = -1; }

void res_take_path(vr_res_t *r, const vr_path_t *p, int self)
{
    for (int i = 0; i < p->n; i++)
        for (int64_t t = p->s[i]; t < p->s[i + 1]; t++) { res_set(r, p->c[i], t, self); res_set(r, p->c[i + 1], t, self); }
    res_park(r, p->c[p->n], p->s[p->n], self);
}

void res_drop_path(vr_res_t *r, const vr_path_t *p, int self, int64_t from_tick)
{
    for (int i = 0; i < p->n; i++)
        for (int64_t t = p->s[i]; t < p->s[i + 1]; t++) {
            if (t < from_tick) continue;
            for (int k = 0; k < 2; k++) {
                size_t ix = ridx(r, p->c[i + k], t);
                if (r->rt[ix] == (int32_t)t && r->ro[ix] == self) { r->rt[ix] = -1; r->ro[ix] = -1; }
            }
        }
    res_unpark(r, p->c[p->n], self);
}

int res_can_park(const vr_res_t *r, int c, int64_t from, int self, int64_t now_tick)
{
    if (r->park_owner[c] >= 0 && r->park_owner[c] != self) return 0;
    for (int64_t t = from; t < now_tick + RES_HZ - 1; t++) {
        size_t i = ridx(r, c, t);
        if (r->rt[i] == (int32_t)t && r->ro[i] != self) return 0;
    }
    return 1;
}

/* ------------------------------------------------------------ distances */
static uint16_t *g_dist[MAP_MAXC];
static const vr_map_t *g_dist_map;

const uint16_t *dist_to(const vr_map_t *m, int goal)
{
    if (g_dist_map != m) { for (int i = 0; i < MAP_MAXC; i++) { free(g_dist[i]); g_dist[i] = NULL; } g_dist_map = m; }
    if (g_dist[goal]) return g_dist[goal];
    int n = m->w * m->h;
    uint16_t *d = malloc(sizeof(uint16_t) * (size_t)n);
    static int q[MAP_MAXC];
    for (int i = 0; i < n; i++) d[i] = DIST_INF;
    int qh = 0, qt = 0;
    d[goal] = 0; q[qt++] = goal;
    while (qh < qt) {
        int c = q[qh++];
        for (int dd = 1; dd <= 8; dd <<= 1) {
            int p = step(m, c, dd);
            int back = (dd == D_E) ? D_W : (dd == D_W) ? D_E : (dd == D_N) ? D_S : D_N;
            if (p >= 0 && ((m->dirs[p] | m->svc[p]) & back) && d[p] == DIST_INF) { d[p] = (uint16_t)(d[c] + 1); q[qt++] = p; }
        }
    }
    g_dist[goal] = d;
    return d;
}

/* ------------------------------------------------------------ space-time A* with motion state */
/* state: (cell, tick, facing 0..3, moving 0/1). A robot at rest may wait, turn in place, start (2 ticks, ends at
 * cruise speed in the next cell) or start-and-stop (3 ticks); a moving robot must cruise on (1 tick) or brake into
 * the next cell (2 ticks); it cannot wait or turn. Every step reserves both of its cells for all of its ticks. */
typedef struct { int32_t cell, tr, g, f, parent; int8_t mode, prof; } node_t;
#define NODE_MAX 300000
static node_t  *g_nodes;
static int32_t *g_heap;
static uint8_t *g_vis;          /* [PLAN_WIN+4][nc][8] search stamp (uint8, cleared every 255 searches) */
static uint8_t  g_stamp;
static int      g_vis_nc;
static int      g_turn90 = 1;
static int      plan_budget = 60000;   /* node expansions per search (VR_PLAN_BUDGET overrides) */
static void budget_init(void) { const char *e = getenv("VR_PLAN_BUDGET"); if (e && atoi(e) > 0) plan_budget = atoi(e); }
static const int DIRBIT[4] = {D_E, D_N, D_W, D_S};

static int g_motion = 1;
void plan_set_motion(int turn90_ticks) { g_motion = turn90_ticks > 0; g_turn90 = turn90_ticks < 1 ? 1 : turn90_ticks; budget_init(); }

static int better(int a, int b)
{
    if (g_nodes[a].f != g_nodes[b].f) return g_nodes[a].f < g_nodes[b].f;
    return g_nodes[a].g > g_nodes[b].g;
}
static void hpush(int *hn, int v)
{
    int i = (*hn)++;
    g_heap[i] = v;
    while (i > 0) { int p = (i - 1) / 2; if (!better(g_heap[i], g_heap[p])) break; int t = g_heap[i]; g_heap[i] = g_heap[p]; g_heap[p] = t; i = p; }
}
static int hpop(int *hn)
{
    int top = g_heap[0];
    g_heap[0] = g_heap[--(*hn)];
    int i = 0;
    for (;;) {
        int l = 2 * i + 1, r = l + 1, b = i;
        if (l < *hn && better(g_heap[l], g_heap[b])) b = l;
        if (r < *hn && better(g_heap[r], g_heap[b])) b = r;
        if (b == i) break;
        int t = g_heap[i]; g_heap[i] = g_heap[b]; g_heap[b] = t; i = b;
    }
    return top;
}

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

static int free_span(const vr_res_t *r, int c, int64_t t, int ticks, int self)
{
    for (int k = 0; k < ticks; k++) if (!res_free(r, c, t + k, self)) return 0;
    return 1;
}

int plan_path(const vr_map_t *m, vr_res_t *r, int self, int start, int start_face, int64_t t0, int goal,
              int service, int64_t now_tick, vr_path_t *out, vr_plan_stats_t *ps)
{
    int nc = m->w * m->h;
    double t_begin = now_ms();
    if (!g_nodes) {
        g_nodes = malloc(sizeof(node_t) * NODE_MAX);
        g_heap = malloc(sizeof(int32_t) * NODE_MAX);
    }
    size_t vis_n = (size_t)(PLAN_WIN + 4) * (size_t)nc * 8;
    if (g_vis_nc != nc) { free(g_vis); g_vis = calloc(vis_n, 1); g_vis_nc = nc; g_stamp = 0; }
    if (++g_stamp == 0) { memset(g_vis, 0, vis_n); g_stamp = 1; }
    ps->searches++;
    const uint16_t *h = dist_to(m, goal);
    int found = -1;
    if (start_face < 0 || start_face > 3) start_face = 0;
#define VIS(tr, cell, mode) g_vis[((size_t)(tr) * (size_t)nc + (size_t)(cell)) * 8 + (size_t)(mode)]
    int why = 0;   /* 1 no road path, 2 expansion budget, 3 node table, 4 every way blocked within the window */
    if (h[start] == DIST_INF) why = 1;
    if (h[start] != DIST_INF) {
        int nn = 0, hn = 0;
        if (!g_motion) start_face = 0;
        g_nodes[0] = (node_t){start, 0, 0, h[start], -1, (int8_t)start_face, PROF_WAIT};
        nn = 1; hpush(&hn, 0);
        VIS(0, start, start_face) = g_stamp;
        int budget = plan_budget;
        while (hn > 0 && nn < NODE_MAX - 16 && budget-- > 0) {
            int ni = hpop(&hn);
            node_t cur = g_nodes[ni];
            int64_t t = t0 + cur.tr;
            int face = cur.mode & 3, moving = cur.mode >> 2;
            ps->expanded++;
            if (!moving && cur.cell == goal && res_can_park(r, goal, t, self, now_tick)) { found = ni; break; }
            if (cur.tr >= PLAN_WIN) continue;
            uint8_t moves = m->dirs[cur.cell] | (service ? m->svc[cur.cell] : 0);
            /* candidate children: (cell, ticks, new facing, new moving, profile) */
            int cc[8], ck[8], cf[8], cm[8], cp[8], nch = 0;
            if (!g_motion) {
                cc[nch] = cur.cell; ck[nch] = 1; cf[nch] = 0; cm[nch] = 0; cp[nch] = PROF_WAIT; nch++;
                for (int d = 0; d < 4; d++) {
                    if (!(moves & DIRBIT[d])) continue;
                    int nx = step(m, cur.cell, DIRBIT[d]);
                    if (nx >= 0) { cc[nch] = nx; ck[nch] = 1; cf[nch] = 0; cm[nch] = 0; cp[nch] = PROF_CRUISE; nch++; }
                }
            } else if (!moving) {
                cc[nch] = cur.cell; ck[nch] = 1; cf[nch] = face; cm[nch] = 0; cp[nch] = PROF_WAIT; nch++;
                for (int d = 0; d < 4; d++) {
                    if (d == face || !(moves & DIRBIT[d])) continue;                 /* turn only towards a way out */
                    cc[nch] = cur.cell; ck[nch] = g_turn90 * (((d + 2) & 3) == face ? 2 : 1); cf[nch] = d; cm[nch] = 0; cp[nch] = PROF_TURN; nch++;
                }
                if (moves & DIRBIT[face]) {
                    int nx = step(m, cur.cell, DIRBIT[face]);
                    if (nx >= 0) {
                        cc[nch] = nx; ck[nch] = 2; cf[nch] = face; cm[nch] = 1; cp[nch] = PROF_ACCEL; nch++;
                        cc[nch] = nx; ck[nch] = 3; cf[nch] = face; cm[nch] = 0; cp[nch] = PROF_STARTSTOP; nch++;
                    }
                }
            } else if (moves & DIRBIT[face]) {
                int nx = step(m, cur.cell, DIRBIT[face]);
                if (nx >= 0) {
                    cc[nch] = nx; ck[nch] = 1; cf[nch] = face; cm[nch] = 1; cp[nch] = PROF_CRUISE; nch++;
                    cc[nch] = nx; ck[nch] = 2; cf[nch] = face; cm[nch] = 0; cp[nch] = PROF_DECEL; nch++;
                }
            }
            for (int k = 0; k < nch; k++) {
                int nx = cc[k], tk = ck[k], mode = cf[k] | (cm[k] << 2);
                int ntr = cur.tr + tk;
                if (ntr > PLAN_WIN + 3) continue;
                if (nx != cur.cell && r->zone[nx]) continue;
                if (h[nx] == DIST_INF) continue;
                if (!free_span(r, cur.cell, t, tk, self)) continue;
                if (nx != cur.cell && !free_span(r, nx, t, tk, self)) continue;
                if (VIS(ntr, nx, mode) == g_stamp) continue;
                VIS(ntr, nx, mode) = g_stamp;
                int g2 = cur.g + tk;
                g_nodes[nn] = (node_t){nx, ntr, g2, g2 + h[nx], ni, (int8_t)mode, (int8_t)cp[k]};
                hpush(&hn, nn);
                nn++;
            }
        }
        if (found < 0) why = budget < 0 ? 2 : nn >= NODE_MAX - 16 ? 3 : 4;
    }
#undef VIS
    double dt = now_ms() - t_begin;
    ps->ms_total += dt;
    if (dt > ps->ms_max) ps->ms_max = dt;
    if (found < 0) { ps->failed++; if (why == 1) ps->fail_nopath++; else if (why == 2) ps->fail_budget++; else if (why == 3) ps->fail_nodes++; else ps->fail_window++; return 0; }
    int len = 0;
    for (int ni = found; g_nodes[ni].parent >= 0; ni = g_nodes[ni].parent) len++;
    if (len > PLAN_MAX) { ps->failed++; ps->fail_len++; return 0; }
    out->n = len;
    int k = len;
    for (int ni = found; ni >= 0; ni = g_nodes[ni].parent, k--) {
        out->c[k] = g_nodes[ni].cell;
        out->s[k] = t0 + g_nodes[ni].tr;
        out->face[k] = (int8_t)(g_nodes[ni].mode & 3);
        if (k > 0) out->prof[k - 1] = g_nodes[ni].prof;
    }
    out->prof[len] = PROF_WAIT;
    ps->found++;
    return 1;
}
