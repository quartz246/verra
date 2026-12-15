# Your job: write a pick program ("skill") for one kind of item

You are the engineer for a robot picking cell. The cell already runs a program for this item (`current_skill.c`), but lines still fail or take too many tries. Write ONE C file, `skill.c`, that implements

    int skill_plan(const vr_frame_t *f, const vr_cand_t *cands, int ncand, vr_plan_t *out);

exactly as described in `verra_skill.h` (read its top comment first: it is the whole contract, including what
each tool can physically hold). `example_hose_coil_v1.c` is a working skill for a different item.
`current_skill.c` is the program the cell runs for THIS item now (the last version that passed the gate). The gate compares your `skill.c` against it, so start from it and fix what still fails.

## The item
Bag of loose parts: a soft, porous bag about 180 x 130 mm and up to 50 mm thick holding about 0.65 kg of small metal parts that collect at one end, 0.90 kg in all. Bags lie flat, 4 to 6 in a tote, overlapping.

## What you have
- `verra_skill.h`    the interface, the limits, the helper functions you may call (vs_*).
- `example_hose_coil_v1.c`   a skill that passed the gate for hose coils.
- `./gate`           the only command you can run. `./gate` builds `skill.c` for the cell, runs it in the
                     simulator against the program in use now (`current_skill.c`) on the same totes, and prints both results and a
                     verdict line `VERDICT pass|fail: reason`. One run takes about a minute. You have at most
                     6 runs - read each result and think before the next one.
- `field/`           what the cell saw and tried on this item so far (read `field/README.md`).

## Rules
- Only `skill.c`. Include the header as `#include "verra_skill.h"`. No includes beyond it, `<math.h>`, `<string.h>`, `<stdint.h>`. No I/O, no malloc,
  no globals that persist (use f->state if you need memory). Under about 150 lines.
- Your code runs as its own process next to a robot arm. The cell checks and clamps everything you return and
  throws away late or out-of-range answers; three bad answers in a row and your skill is unloaded.
- You pass when your skill finishes at least as many lines as the program in use now (`current_skill.c`), is a CLEAR win (at least 10%
  fewer tries per line, or a done rate clearly above the control's), and the cell dropped none of your attempts.
  A result within noise does not pass.
- Stop as soon as a gate run says `VERDICT pass`. Then reply with three lines: what the item needed, what your
  skill does, and the numbers from the passing run. If you run out of tries, say what you learned.
