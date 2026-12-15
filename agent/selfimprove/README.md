# Self-improvement: an engineer agent improves the floor's pick programs, round by round

This folder holds the record of an automated loop in which an AI engineer agent writes a better pick program
("skill") for one item kind, a gate decides whether it is better, and a held-out test measures the result. Everything
runs on the **simulated world** (`../../world`) with the real cell software built for Linux (`../../cell`). No person
edits a program during the loop. The loop, the harness and the cell were all written by AI agents (Claude) under the
direction of one person.

## The loop (selfimprove_loop.py, one kind at a time)
- **Round 0**: the built-in picker's score on the held-out set: seeds 101, 102, 103 x 200 order lines = 600 lines.
- **Round N**:
  1. field data: the current program runs 60 lines on a fresh seed (300+N). The agent gets what a field engineer
     would see: camera height maps, every attempt and whether it held. It gets no item positions and no miss reasons.
  2. the engineer agent (Claude, headless, in a sandbox, only tool `./gate`) gets a supplier's catalogue line for the
     kind (`../catalogue.json`), the field data and the current program, and writes a new one;
  3. the gate runs the new program against the current one on the same two seeds (21+2(N-1), 22+2(N-1)) and passes it
     only on a clear win (and only if every answer arrives within the time budget);
  4. the held-out score of whatever program is in use after the round.
- A round without a gate pass keeps the previous program and its numbers. Two such rounds in a row end the kind; at
  most 4 rounds per kind (6 for the first three kinds). Every round is recorded, including the failures.

## Results (simulated world, Linux build, motion none, 600 held-out lines per round, Dec 13)

| kind | round 0 (built-in) done | best done | program | rounds | gate passes / fails | first try 0 -> best | physical ceiling |
|---|---|---|---|---|---|---|---|
| gear shaft | 86.8% | 99.5% | shaft_v6 | 3 | 1 / 1 (+1 with no gate run) | 25.5% -> 90.0% | 0.98 (fingers) |
| polybag | 92.0% | 98.7% (r1, r2); 98.0% in use | polybag_v6 | 6 | 4 / 2 | 36.5% -> 67.5% | 0.63 (suction) |
| paint tin on its side | 98.7% | 98.7% | built-in | 2 | 0 / 2 | 65.7% | 0.95 |
| steel blank (flat plate) | 36.3% | 100.0% | flat_plate_v1 | 3 | 1 / 2 | 35.5% -> 97.8% | 0.98 |
| bag of loose parts | 30.7% | 66.0% (r3); 65.5% in use | parts_bag_v3 | 4 | 3 / 1 | 4.3% -> 37.8% | 0.78 |
| sack of grit | 49.0% | 58.3% (r2); 56.5% in use | heavy_sack_v2 | 4 | 2 / 1 (+1 with no gate run) | 20.5% -> 21.2% | 0.78 |
| open-end spanner | 92.0% | 99.5% | spanner_v3 | 4 | 3 / 1 | 59.7% -> 64.5% | 0.98 (fingers) |
| sheet panel (leaning) | 92.7% | 97.2% (r2); 96.7% in use | lean_panel_v4 | 4 | 4 / 0 | 39.3% -> 77.8% | 0.74 (fingers) |

Every round with its interval, agent seconds, gate runs and program size: `curve.json` (key `kinds`).

**Physical ceiling** = the success chance of the single best grasp a picker could choose if it knew the true item
poses (searched over 20 tote states, best tool). Compare it with the first-try rate, not the done rate (a line may
retry). It is an estimate, not a strict bound: polybag_v6 (67.5%) and lean_panel_v4 (77.8%) went past it on first try.

**Floor timeline** (`curve.json` key `timeline`): the new kinds join the car-factory floor one at a time, in the
order their loops finished. Each step reports the whole floor's done rate with the new kind on the built-in picker,
then on its program (600 lines per arm, 3 cells, the gear shaft on shaft_v6 throughout).

## Noise and honesty notes
- Held-out runs are not bit-for-bit repeatable (3 cells share one simulated world). The same program on the same seeds
  gave 85.2% then 86.8% (shaft) and 98.2% then 98.7% (tin). Treat changes of 1-2 points as noise.
- A gate pass is decided on 2 gate seeds; a program that passed can still score lower on the held-out set
  (heavy_sack_v2 vs v1, lean_panel_v3 vs v2). The loop keeps the newest passing program; the table shows both.
- The loop's agent may not use item truth; the ceiling search does (it is a measuring stick, not a picker).
- Simulated world only. None of these programs has been tried on a physical arm.

## Files
`<kind>/round_N/` (held-out results, field data, gate reports), `<kind>/rounds.json`, `curve.json`, `timeline.json`,
`timeline/` (floor runs). Scripts: `../selfimprove_loop.py`, `../harness.py`, `../../cell/tools/{heldout_eval.sh,
kind_report.sh,skill_gate.sh,floor_eval.py}`.
