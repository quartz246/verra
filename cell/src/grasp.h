/* SPDX-License-Identifier: MIT
 * grasp.h - suction grasp choice on a height-map frame: the rule (from cell.c) and the learned net.
 * Plain C, no libraries. Same code runs in vr_cell on QNX and, as libgrasp.so, in the Linux training tools.
 */
#ifndef GRASP_H
#define GRASP_H
#include <stdint.h>

#define GR_CUP_R      0.018f      /* suction cup radius, metres */
#define GR_MAX_CAND   4096
#define GR_FINE       16          /* fine patch: 16 x 16 pixels around the candidate */
#define GR_COARSE     8           /* coarse patch: 8 x 8 cells of GR_POOL pixels */
#define GR_POOL       4
#define GR_NSCAL      10    /* 6 + wider roughness + surface extent min/max/asymmetry (Dec 13 ablation) */
#define GR_NFEAT      (GR_FINE*GR_FINE + GR_COARSE*GR_COARSE + GR_NSCAL)

typedef struct {
    int w, h; float x0, y0, res, zfloor;
    float *z;                     /* w*h heights (NaN filled by gr_frame_fill) */
} gr_frame_t;

typedef struct {
    float x, y, z;                /* cell frame, metres; z = expected surface height under the cup */
    float score;                  /* rule: clearance metres; net: predicted success 0..1 */
    int   px, py;                 /* pixel */
    int   patch;                  /* rule: patch number (0 = highest); net: -1 */
} gr_cand_t;

/* Replace NaN (no return) by the max of valid 4-neighbours (3 passes), the rest by zfloor. Needs w*h scratch floats. */
void gr_frame_fill(gr_frame_t *f, float *scratch);

/* The rule (cell.c): highest flat patch (pixels within 6 mm of the seed, 4-connected) big enough for the cup,
 * at the point deepest inside it and near its middle. Returns up to max candidates, one per patch, highest first.
 * scratch: needs gr_rule_scratch_bytes(w,h) bytes. */
long gr_rule_scratch_bytes(int w, int h);
int  gr_rule(const gr_frame_t *f, gr_cand_t *out, int max, void *scratch);

/* rule2: the stronger hand-written chooser (flat surfaces, cup fits 18 mm inside the edge, nearest the centre,
 * bigger and higher surfaces first). Same scratch size as gr_rule. */
int  gr_rule2(const gr_frame_t *f, gr_cand_t *out, int max, void *scratch);

/* two-finger gripper (v1.5): max opening, finger thickness along the closing direction, breadth */
#define GR_F_MAXOPEN 0.110f
#define GR_F_T       0.012f
#define GR_F_B       0.020f
typedef struct { float x, y, z, yaw, open, score; } gr_fcand_t;   /* z = finger tip height; yaw = closing direction */
int  gr_fingers(const gr_frame_t *f, gr_fcand_t *out, int max);

/* Height under the cup at (x,y): mean of the frame within the cup radius, over pixels within 6 mm of the
 * highest such pixel (what the cup will touch first). */
float gr_cup_z(const gr_frame_t *f, float x, float y);

/* Net features of a candidate pixel (GR_NFEAT floats). */
void gr_features(const gr_frame_t *f, int px, int py, float zc, float *feat);

/* Net candidates: every `stride` pixels above zfloor+5 mm, plus the rule's candidates. Returns count. */
int  gr_net_cands(const gr_frame_t *f, int stride, gr_cand_t *out, int max, void *scratch);

/* Score candidates with the net (weights in grasp_net_weights.h). Returns index of the best. feat: GR_NFEAT floats. */
int  gr_net_score(const gr_frame_t *f, gr_cand_t *c, int n, float *feat);
float gr_net_eval(const float *feat);   /* one candidate */
int  gr_net_loaded(void);               /* 1 if real trained weights are compiled in */
#endif
