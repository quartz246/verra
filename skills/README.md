# Skills: pick programs for one item kind

A **skill** is a small C program that plans grasp attempts for one item kind (for example gear shafts) when the
built-in chooser of `vr_cell` does badly on it. Each skill runs as its own process and answers the cell's request with
a short list of attempts. The cell treats the answer as untrusted and checks it (see "The skill fence" in
`../cell/README.md`): 50 ms budget, every attempt checked, three strikes switch the skill off on that cell.

**Who wrote them.** Almost every `.c` file here was written by an engineer agent (an AI agent run headless by
`../agent/harness.py` or the floor's ops agent) and accepted only after passing a gate: the new program against the
current one on the same simulated seeds, with a clear margin. The harness changes one line in a skill: the
`#include` of `verra_skill.h`. The whole system was built by AI agents under the direction of one person.

## Interface
A skill includes `../common/verra_skill.h` (frozen v1) and implements one function that gets the camera height map
of the tote (float32 metres, NaN = no return), the kind, the recent attempt log of this cell, and returns up to N
attempts (tool, x, y, z, yaw, finger opening, speed, press, dwell). Helpers for common height-map work are in
`../cell/src/vs_lib.c`.

## Build and run
    cd ../cell
    make skill SKILL=../skills/shaft_v6.c                       # Linux: build/linux/skills/shaft_v6
    bash -c 'source ~/qnx800/qnxsdp-env.sh && make skill SKILL=../skills/shaft_v6.c TARGET=qnx'   # QNX 8.0 x86_64
    build/linux/skills/shaft_v6 --name shaft_v6                 # one runner per skill
    VERRA_SKILL_MAP="7:shaft_v6,15:shaft_v6" build/linux/vr_cell ...   # or the brain names the skill per order line
On a running QNX floor: `../cell/tools/deploy_skill_qnx.sh shaft_v6` puts the binary into the guest and starts its
runner (prints READY); the brain's skill command is sent after READY.

## Results
All numbers: simulated world, Linux build of `vr_cell`, motion none, fully automated, 600 held-out lines per program
(seeds 101-103 x 200 that the agent never saw), Dec 13. "done" = order lines finished without going to the problem
shelf, [95% interval]. Programs not listed under "in use" are kept as written and are not used.

| kind | built-in | program in use | done (built-in -> program) | first try | tries per line | exceptions |
|---|---|---|---|---|---|---|
| gear shaft | built-in | shaft_v6 | 86.8% -> 99.5% [98.5, 99.8] | 25.5% -> 90.0% | 2.85 -> 1.15 | 79 -> 3 |
| polybag | built-in | polybag_v6 | 92.0% -> 98.0% [96.5, 98.9] | 36.5% -> 67.5% | 2.50 -> 2.01 | 48 -> 12 |
| paint tin on its side | built-in | none (2 tries, both failed the gate) | 98.7% | 65.7% | 1.62 | 8 |
| steel blank (flat plate) | built-in | flat_plate_v1 | 36.3% -> 100.0% [99.4, 100] | 35.5% -> 97.8% | 0.40 -> 1.02 | 382 -> 0 |
| bag of loose parts | built-in | parts_bag_v3 | 30.7% -> 65.5% [61.6, 69.2] | 4.3% -> 37.8% | 4.93 -> 3.92 | 416 -> 207 |
| sack of grit | built-in | heavy_sack_v2 | 49.0% -> 56.5% [52.5, 60.4] | 20.5% -> 21.2% | 4.14 -> 7.36 | 306 -> 261 |
| open-end spanner | built-in | spanner_v3 | 92.0% -> 99.5% [98.5, 99.8] | 59.7% -> 64.5% | 1.71 -> 2.02 | 48 -> 3 |
| sheet panel (leaning) | built-in | lean_panel_v4 | 92.7% -> 96.7% [94.9, 97.8] | 39.3% -> 77.8% | 2.74 -> 1.50 | 44 -> 20 |

Read with care:
- **sack of grit**: heavy_sack_v2 passed its gate, but on the held-out lines it scored below heavy_sack_v1 (58.3%);
  the two are within noise of each other, and both nearly double the tries per line. A small gain bought with more tries.
- **spanner_v1** had fewer exceptions but its first-try rate fell to 8.5%; v2 and v3 recovered it. Mixed rounds are
  kept in `../agent/selfimprove/curve.json`.
- **lean_panel_v3** scored below v2 on done (94.2% vs 97.2%) while improving first try; v4 is the one in use.
- Runs are not bit-for-bit repeatable: the same program on the same seeds moved 1-2 points between runs.
- Earlier notes on shaft_v1/v2 and polybag_v1/v2 (first gates, one too lenient) are in `HISTORY.md`.

## Known limits
Every result is on the simulated world (rules in `../world/PROTOCOL.md`), not a physical arm. A skill is written for one
kind as the simulator draws it; it has not been checked against real items.
