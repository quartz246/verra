# Verra simulated world: `worldsim.py`

A **simulated** picking world for the Verra cells: stock totes of items, a 3D camera that returns height maps, and
rules that decide whether a suction or two-finger grasp holds. It exists so the real cell software (`../cell`) can be
developed and measured without a physical arm. Nothing here is a physics engine; it is a small set of explicit rules
(full text in `PROTOCOL.md`).

**Who wrote it.** The code in this folder was written by AI agents (Claude) under the direction of one person.

## Run
    python3 worldsim.py --port 9320 --hub 127.0.0.1:9610 --ctl 127.0.0.1:9621 --scenario ecommerce --seed 1 \
        [--finite-stock] [--stock-totes 1000-1397] [--cams overhead|overhead_pt|one|two] [--kinds k1,k2]
Python 3 with numpy. Cells talk to it over TCP (FRAME / GRASP / FGRASP / PLACE / DROP / SAVE / NAME / NUDGE); it
sends telemetry as UDP JSON to the hub. On the integration floor it is started only by
`../cell/tools/restart_world.sh SCENARIO SEED` (the control port refuses scenario changes, so the world and the brain
cannot run different catalogues).

## What is simulated
- **Items and totes**: 28 item kinds made of boxes, cylinders and soft "pillow" bodies with mass, dropped into a tote
  and settled (lowest of 5 random drops, upper-envelope settling). Scenarios (`scenarios/*.json`) map 24 SKUs to kinds:
  ecommerce (8 train kinds + 4 held-out kinds), car_factory (8 kinds never used for training), and 6 extra hard kinds
  for the adaptation tests. Supplier-style descriptions: `../agent/catalogue.json`.
- **Camera**: a height map of the tote interior, 200 x 134 cells at 3 mm, 1 mm noise, 0.5 mm steps, dropouts on steep
  surfaces. Default: an ideal overhead view with no shadows. Optional angled cameras with ray-cast shadows, see below.
- **Suction**: seal (flatness and curvature under an 18 mm cup, porosity) times hold (vacuum force against weight,
  lever arm from the centre of mass, peel). **Fingers**: opening, span, friction against weight, twist, collisions.
- **Finite stock** (optional): 6 items per stock tote, no silent refill.

## Measured on this world (Linux, Dec 12-13)
**Physical ceiling per kind**: a search over grasp points using the true item poses, 20 tote states per kind; mean of the
best single grasp's success chance. Examples: box_small 0.98, tin_lying 0.95, polybag 0.63, gear shaft 0.00 by suction
but 0.98 by fingers, heavy_sack 0.78, flat_plate 0.98. Full table in PROTOCOL.md. It is an estimate (6 mm grid,
20 states), not a strict bound.

**Cameras**, built-in picker, all 28 kinds, seeds 101-103 x 100 lines = 8100 lines per arm:

| camera | lines done | first try |
|---|---|---|
| ideal overhead (no shadows; not a real camera) | 92.7% | 72.0% [71.0, 73.0] |
| one overhead point camera, with shadows | 92.5% | 65.7% [64.6, 66.7] |
| one angled camera | 92.4% | 56.2% [55.2, 57.3] |
| two angled cameras, fused | 92.9% | 67.7% [66.7, 68.7] |
| two angled cameras, net retrained on fused frames | 92.4% | 68.7% [67.7, 69.7] (within run noise of the old net: a rerun of "two" gave 68.2%) |

The second camera adds 11.5 first-try points over one angled camera. Done rates are equal within noise because the
ladder retries.

## Known limits
- Rules, not a physics engine: no item dynamics during a grasp, no deformation beyond the rules, straight-down approach
  only, the arm itself never blocks the camera.
- Probably harsher than a real bellows cup on tilted cartons and curved bottles (see PROTOCOL.md).
- Runs are not bit-for-bit repeatable when several cells share one world: the same program on the same seeds moved
  1-2 points between runs (e.g. 85.2% then 86.8% done).
