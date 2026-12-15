# Verra picking cell: `vr_cell`

`vr_cell` is the control program for one robot picking cell: one arm at a station, a tote of mixed items arrives, and the
cell picks the item an order line asks for and places it in the order tote. One process runs per cell. It is written in
plain C, and the same source builds for QNX 8.0 (x86_64 and aarch64) and for Linux (development).

**What is real and what is simulated.** The cell software is real: messaging with the floor's brain, the pick ladder,
the grasp chooser, the 1 kHz arm loop and the fence around add-on pick programs. The **world is simulated**: totes,
items, the 3D camera, suction and finger physics are `../world/worldsim.py` (see `../world/README.md`). There is no
physical arm. Every number below says what it was measured on.

**Who wrote it.** The code in this folder was written by AI agents (Claude) under the direction of one person.

## Parts
| path | what |
|---|---|
| src/vr_cell.c | one process per cell: brain client, pick ladder, skill fence, telemetry, plain-word trace |
| src/arm.c | arm loop at 1 kHz: SCHED_FIFO, absolute-time timer (`TIMER_PRECISE` on QNX), joint-space travel, lateness histogram |
| src/grasp.c | grasp chooser: the rule, the net's features and inference (plain C), two-finger candidates |
| src/grasp_net_weights.h | trained net weights (written by net/train.py) |
| src/ipc.c, skill_ipc.c | QNX native messages (name_open / MsgSend) to the brain and to skills; UNIX datagrams on Linux |
| src/net.c | telemetry (UDP JSON) and the TCP client of the simulated world |
| src/vr_skill.c, vs_lib.c | the runner and helper library for add-on pick programs ("skills"), see ../skills/README.md |
| net/ | training data generator, numpy training, C-equals-numpy check |
| tools/ | dev loop, A/B and held-out evaluation, skill gate, field reports, deploy to a running QNX target |

## Build
    make                                                     # Linux: build/linux/{vr_cell,fake_brain,libgrasp.so}
    bash -c 'source ~/qnx800/qnxsdp-env.sh && make qnx'      # QNX 8.0 x86_64: build/qnx-x86_64/vr_cell
    bash -c 'source ~/qnx800/qnxsdp-env.sh && make qnx-arm'  # QNX 8.0 aarch64le (builds; not run on a board yet)
    make skill SKILL=../skills/shaft_v6.c [TARGET=qnx]       # one skill = one process

## Run on Linux (cell-only dev loop)
    bash tools/run_dev.sh NAME PICKS CELLS "--grasp net --motion none" "--seed 11 [--kinds shaft]"
starts the simulated world, a small telemetry sink, a stand-in brain (`tools/fake_brain`, not the product brain) and
CELLS `vr_cell` processes; writes `runs/NAME/telemetry.jsonl` and `summary.txt`. `OFF=0|20|40|60` shifts the ports so
four runs can share a machine.

## Run on QNX 8.0
The floor runs the brain, robot processes, cells and skills on one QNX 8.0 target (a virtual machine); the simulated
world and the hub stay on a development host (10.0.2.2 from the target). On the target:

    VERRA_WORLD=10.0.2.2:9320 VERRA_HUB=10.0.2.2:9610 ./vr_cell --cell 0 --grasp net --motion rt --program program.txt
    ./shaft_v6 --name shaft_v6                               # a skill runner (attaches verra/skill/shaft_v6)

A skill built after the target started is put in and started with `tools/deploy_skill_qnx.sh NAME` (prints READY);
send the brain's skill command only after READY, or the cells count the skill as not answering and switch it off.

## The pick ladder (fully automated)
1. suction at the best spot the chooser finds; 2. other spots (at most 2 more); 3. tool change to two fingers (at most
2 tries); 4. nudge the pile, new frame, one more pass; then the tote goes to the problem shelf
("could not pick the gear shaft after N tries: to the problem shelf"). A skill named by the brain for the line plans
the attempts instead of the built-in chooser; the fence checks every attempt.

## The skill fence
A skill is a separate process. Each request has a 50 ms budget, enforced by a helper thread in the cell so that a
skill that never answers cannot hold the cell. Every planned attempt is checked: tool, finite numbers, inside the
tote, height, reach, finger opening; speed, press and dwell are clamped. A late, missing, malformed or out-of-range
answer is a strike; three strikes for one skill switch it off on that cell and the built-in chooser takes over.

## Measured (with what it was measured on)
Grasp chooser, first-try success, simulated world, Linux build, motion none, 2000 picks per arm, Dec 12-13:

| chooser | held-out kinds | car-factory kinds |
|---|---|---|
| net (current, 330 features) | 70.0% [68.0, 72.0] | 56.5% |
| net (previous, 326 features) | 65.6% | 56.8% |
| GQ-CNN-style net we trained (comparison only) | 61.4% | 53.4% |
| rule2 | 52.4% | 50.7% |
| rule | 37.0% | 37.4% |

Our arm loops next to a stalling program, **on QNX 8.0 in a virtual machine**: three cells ran their 1 kHz arm loops
while each also called a test skill that stalls 120 ms per call (2457 calls, every one cut off at our 50 ms budget).
The cells kept picking with the built-in chooser.

Fence test, QNX 8.0 virtual machine: test skills that stall, crash or answer out of range were contained; each was
switched off after three strikes while the cell went on picking with the built-in chooser.

Cameras (simulated world, Linux, 8100 lines per arm, all 28 kinds, Dec 13): see ../world/README.md. Self-improvement
by an engineer agent: see ../agent/selfimprove/README.md.

## Known limits
- The world, the camera and the physics are simulated and simple (rules in ../world/PROTOCOL.md). No result here has
  been checked on a physical arm.
- Most evaluations run with `--motion none` (no arm motion) to measure grasp choice; motion is checked separately.
- The net was trained only on the 8 "train" kinds of the simulated world; held-out and car-factory kinds were never
  used for training, but they come from the same simulator.
- Our timing numbers come from one virtual machine on a shared host, not from a dedicated board.
