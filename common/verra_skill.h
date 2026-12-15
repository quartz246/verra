/* SPDX-License-Identifier: MIT
 * verra_skill.h - v1, frozen Dec 13 by Fable (drafted by qnx3). Change requests by message. A "skill" is a pick program for one kind of item:
 * one C file with one pure function, written by a person or by the engineer agent, built into its own process
 * (vr_skill) and fenced by vr_cell. Generated code never runs inside vr_cell or the 1 kHz arm loop.
 *
 * ---------------------------------------------------------------------------------------------- the contract
 *   int skill_plan(const vr_frame_t *f, const vr_cand_t *cands, int ncand, vr_plan_t *out);
 *
 * Called once per pick line (and again after a nudge) with the camera frame of the stock tote and the built-in
 * chooser's candidates. Fill out->a[0..n-1] with up to VS_MAX_ATTEMPTS attempts, best first, and return n.
 * The cell tries them in order until one holds. Return 0 to say "use the built-in chooser"; < 0 = error.
 *   - PURE: no I/O, no syscalls, no globals that persist, no malloc. Only f->state (VS_STATE_BYTES, kept by the
 *     runner per kind between calls, zero at start) may be read and written.
 *   - FAST: the cell waits at most 50 ms for the answer (runner + transport included), then uses the built-in.
 *   - Inputs are read-only. Coordinates: cell frame, metres, z up (same as frames and help answers).
 *   - Everything you return is CHECKED and CLAMPED by vr_cell (fence): points must lie inside the tote interior
 *     (f->tx0..tx1, f->ty0..ty1) and within reach; z within [zfloor, zfloor + 0.30]; speeds, press and dwell are
 *     clamped to the VS_* limits below; finger opening to VS_F_MAXOPEN. An out-of-range attempt is dropped and
 *     counts a strike; a late, crashed or garbage answer counts a strike and the built-in chooser is used.
 *     3 strikes in a row and the cell unloads the skill (rollback) and says so in telemetry.
 *
 * ---------------------------------------------------------------------------------------------- the tools
 * Suction cup: radius 18 mm, comes straight down (no tilt). Holds if the whole cup lies on ONE flat-enough face
 *   (tilt under ~15-30 deg, curvature/wrinkles under ~3-5 mm across the cup) and the item's centre of mass is close
 *   enough to the cup for its weight. z = the surface height where the cup should touch (vs_cup_z gives it).
 * Two fingers: close along `yaw` (radians, the direction from one finger to the other), opened to `open` metres
 *   (max VS_F_MAXOPEN), finger tips at height z. Each finger is 12 mm thick (along yaw) and 20 mm broad; the
 *   fingers need free space down to z just OUTSIDE the item on both sides; both must touch the SAME item with its
 *   sides roughly perpendicular to yaw (friction cone ~25 deg); grip near the middle of the item along the jaw,
 *   heavy items twist out if the jaw is far from their centre of mass. Use: shafts, coils, bags, anything round.
 * A tool change (suction <-> fingers) costs ~3 s of arm time; a nudge (stir the tote, new frame) ~4 s.
 *
 * Example (hose coil, fingers on the narrowest tube section, centred):  see cell/skills/hose_coil_v1.c
 */
#ifndef VERRA_SKILL_H
#define VERRA_SKILL_H
#include <stdint.h>

#define VS_VERSION        1       /* v1.1 (Dec 14) adds VS_TOOL3 / vs_tool3_t, backward compatible */
#define VS_MAX_ATTEMPTS   6
#define VS_MAX_CANDS      64
#define VS_STATE_BYTES    256
#define VS_LOG_N          32

enum { VS_SUCTION = 0, VS_FINGERS = 1, VS_TOOL3 = 2 };   /* VS_TOOL3 (v1.1, Dec 14): the tool this program ships (see below) */

/* cell limits (the fence clamps to these) */
#define VS_CUP_R          0.018f   /* m */
#define VS_F_MAXOPEN      0.110f   /* m */
#define VS_F_T            0.012f   /* finger thickness along yaw, m */
#define VS_F_B            0.020f   /* finger breadth, m */
#define VS_SPEED_MIN      0.05f    /* final approach speed, m/s */
#define VS_SPEED_MAX      0.80f
#define VS_PRESS_MAX_MM   15.0f    /* suction: how far below z the cup may be pushed (bellows stroke) */
#define VS_DWELL_MAX_MS   1500

/* one earlier attempt on this kind at this cell (newest first): what a field engineer could see, no truth */
typedef struct {
    uint8_t tool, held, layer, pad;   /* held: 1 the item came up, 0 missed */
    float   dx, dy, z, yaw;           /* grasp point relative to the frame's highest point, metres; z absolute */
} vr_log_t;

typedef struct {
    int    w, h;                      /* pixels */
    float  x0, y0, res;               /* pixel (i,j) centre = (x0 + (i+0.5)*res, y0 + (j+0.5)*res) */
    float  zfloor, zwall;             /* tote inner floor height, top of the tote wall */
    float  tx0, ty0, tx1, ty1;        /* tote interior in the cell frame (the fence bounds) */
    const float *z;                   /* w*h heights, row-major, row j = y increasing; holes already filled */
    int    kind;                      /* SKU of the tote (the brain's line); for the skill's own bookkeeping */
    int    pass;                      /* 0 first plan for this line, 1 after a nudge */
    const vr_log_t *log; int nlog;    /* recent attempts on this kind at this cell, newest first */
    uint8_t *state;                   /* VS_STATE_BYTES kept per kind by the runner; zero at start */
    const struct vs_tool3 *tool3;     /* v1.1: the numbers of the tool this program ships (NULL if none); appended,
                                         so programs built against v1 are unaffected */
} vr_frame_t;
/* ---------------------------------------------------------------------------------------------- v1.1: your own tool
 * A program may ship ONE tool of its own design: a file <program name>.tool.json beside <program name>.c, e.g.
 *   {"name": "twin_cup_25", "family": "suction", "cups": 2, "cup_d_mm": 50, "spacing_mm": 80, "bellows_mm": 15, "mass_kg": 0.4}
 *   {"name": "long_jaw", "family": "fingers", "finger_len_mm": 120, "max_open_mm": 150, "pad_w_mm": 30, "grip_n": 60, "mass_kg": 0.6}
 *   {"name": "flat_magnet", "family": "magnet", "face_w_mm": 60, "face_l_mm": 100, "pull_n": 300, "mass_kg": 0.8}
 * Ranges (the cell refuses a tool outside them, and says why): suction cups 1|2, cup_d_mm 20..60, spacing_mm 40..150
 * (2 cups, centre to centre, along the attempt's yaw), bellows_mm 5..25; fingers finger_len_mm 40..160, max_open_mm
 * 30..180, pad_w_mm 10..40, grip_n 10..80; magnet face_w_mm 20..120, face_l_mm 20..200 (long side along yaw), pull_n
 * 50..600; mass_kg 0.05..1.5. It hangs in tool rack slot 3; using it costs a tool change like the others.
 * In an attempt set tool = VS_TOOL3; x, y, z, yaw (and open for fingers) mean what they mean for the built-in tool of
 * the same family. A SIMULATED tool model judges it (world/PROTOCOL.md): a wider cup pulls harder and resists more
 * lever but must seal over a larger patch; two cups each need their own seal; longer fingers reach deeper but twist
 * more; a magnet holds only steel goods, pull falls fast with air gap and with less flat contact (a round bar is weak),
 * and it can lift a touching steel neighbour too. */
enum { VS_FAM_NONE = 0, VS_FAM_SUCTION = 1, VS_FAM_FINGERS = 2, VS_FAM_MAGNET = 3 };
typedef struct vs_tool3 {
    uint8_t family, cups; uint16_t pad;
    float cup_d, spacing, bellows;            /* metres */
    float finger_len, max_open, pad_w, grip_n;
    float face_w, face_l, pull_n;
    float mass_kg;
    char  name[32];
} vs_tool3_t;

typedef struct {
    uint8_t tool;                     /* VS_SUCTION | VS_FINGERS */
    uint8_t source;                   /* 0 rule, 1 rule2, 2 net, 3 fingers */
    uint16_t pad;
    float   x, y, z;                  /* suction: touch point; fingers: grasp centre, tip height */
    float   yaw, open;                /* fingers only */
    float   score;                    /* the built-in chooser's score (net: predicted success 0..1) */
} vr_cand_t;

typedef struct {
    uint8_t tool;                     /* VS_SUCTION | VS_FINGERS */
    uint8_t nudge_first;              /* 1: stir the tote and take a new frame before this attempt (then the
                                         remaining attempts are re-planned on the new frame, pass = 1) */
    uint16_t dwell_ms;                /* suction: vacuum settle before lifting; fingers: close time */
    float   x, y, z;
    float   yaw, open;                /* fingers */
    float   approach_speed;           /* m/s for the last 5 cm down */
    float   press_mm;                 /* suction: go this far below z (0..VS_PRESS_MAX_MM) */
} vr_attempt_t;

typedef struct {
    int n;
    vr_attempt_t a[VS_MAX_ATTEMPTS];
    char note[64];                    /* free text, shown in telemetry ("skill" note) */
} vr_plan_t;

int skill_plan(const vr_frame_t *f, const vr_cand_t *cands, int ncand, vr_plan_t *out);

/* ---------------------------------------------------------------------------------------------- helpers
 * Linked into every skill (cell/src/vs_lib.c, plain C, no I/O). All take cell-frame metres. */
float vs_z(const vr_frame_t *f, float x, float y);               /* height at a point (clamped to the frame) */
float vs_cup_z(const vr_frame_t *f, float x, float y);           /* where a cup at (x,y) touches first */
float vs_slope_deg(const vr_frame_t *f, float x, float y);       /* plane fit over the cup disc: tilt, degrees */
float vs_rough_mm(const vr_frame_t *f, float x, float y);        /* largest deviation from that plane, mm */
float vs_edge_dist(const vr_frame_t *f, float x, float y);       /* distance to the edge of the flat surface
                                                                    containing (x,y) (steps > 6 mm), metres, max 0.1 */
/* width of the item across (x,y) along yaw: walks both ways until the height drops by `drop` metres
 * (0 = auto: half the height above the floor, 6..30 mm). Returns width (m) or -1; *cx,*cy = midpoint. */
float vs_width(const vr_frame_t *f, float x, float y, float yaw, float drop, float *cx, float *cy);
/* free room for one finger centred at (x,y) (footprint VS_F_T x VS_F_B, long side across yaw):
 * the highest surface under it, metres. A finger fits down to z if this is <= z - 0.003. */
float vs_finger_floor(const vr_frame_t *f, float x, float y, float yaw);
typedef struct { float area_m2, cx, cy, zmean, tilt_deg, edge_m; } vs_patch_t;
/* the flat surface (neighbour steps < 6 mm) containing (x,y): area, centroid, mean height, tilt, and the
 * largest distance from its edge reached anywhere inside it. Returns 0 if (x,y) is on the tote floor. */
int   vs_patch(const vr_frame_t *f, float x, float y, vs_patch_t *out);
void  vs_highest(const vr_frame_t *f, float *x, float *y, float *z); /* the highest point of the frame */
#endif
