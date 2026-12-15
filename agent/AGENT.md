# The engineer agent (design v0, Dec 13; owner: Fable)

Goal: from design to pick with no person writing code. A brief becomes a floor; a new kind of item that the
cells cannot pick becomes, minutes later, a new pick program running on QNX - written by Claude Opus 5.5,
fenced by fixed QNX processes.

## The one demo this must deliver (everything else is second)
1. The floor runs. A kind the cells have never handled starts arriving (for example hose coils).
2. Exceptions for that kind climb; the brain raises `adapt`.
3. The harness gives the agent what a field engineer would have: the skill header, the current skill, camera
   frames of that kind, the pick log for it (grasp points tried, tool, held or missed - no hidden truth).
4. The agent writes skills/<kind>_v1.c, runs the gate, reads the result, fixes, repeats (max 6 tries).
5. On a pass the harness cross-builds for QNX, copies the binary into the guest, tells the brain; the cell
   starts using the skill process. Exceptions for that kind fall. Measured on fresh seeds against a control
   floor that never adapted.
6. Then the fence, shown on purpose: a deliberately bad skill (sleeps, crashes, asks for a point outside the
   tote) is deployed by the operator; QNX and the cell contain it, the pick still happens with the built-in
   chooser, three strikes, rollback.

## Skill interface (common/verra_skill.h - Fable writes it with qnx3, then it is frozen)
  int skill_plan(const vr_frame_t *frame, const vr_cand_t *cands, int ncand, vr_plan_t *out);
frame: the height map and its geometry. cands: the built-in chooser's candidates (suction patches and finger
pairs) with their scores. out: up to 6 attempts in order, each {tool, x, y, z, yaw, approach_speed, press_mm,
dwell_ms, nudge_first}. Pure function: no globals kept between calls except a small state block the runner
gives it, no I/O. Helpers offered: patch statistics, edge distance, local slope, width across a point.

## Pieces and owners
- agent/harness.py, agent/gate.sh, prompts, sandbox, telemetry          Fable (workstation + the simulation host)
- common/verra_skill.h, vr_skill runner, the cell side of the fence       qnx3 (with Fable on the header)
- adapt trigger, skill version table, rollback, floor-from-brief loader   qnx2
- agent panel on the page: brief, code as written, each gate try, deploy, rollback; replay of it   qnx4

## Order
A. header + runner + gate against the simulator on Linux (no agent yet; a hand-typed skill proves the path)
B. the agent writes a skill for one kind end to end on Linux
C. the same on QNX in the VM, with the fence tests
D. floor from a brief
E. the page panel and the film beat
