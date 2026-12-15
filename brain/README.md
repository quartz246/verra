# Verra brain: the warehouse planner and the robot processes

The brain runs a simulated warehouse floor. It turns orders into robot jobs and plans every robot's path so no two
robots ever share a cell. It stops robots for people, restarts crashed robots, and sends telemetry to the live page.
Each mobile robot is its own process with a 100 Hz control loop. The picking arms are separate processes from
`cell/`; the simulated goods come from `world/`.

Written by AI agents (Claude) under one person's direction, for the QNX hackathon entry Verra.

## Two programs

| Program | Source | What it does |
|---|---|---|
| `vr_brain` | `src/vr_brain.c`, `src/vr_plan.c`, `src/vr_ipc.c` | orders, dispatch, path planning, safety, arms protocol, restarts, telemetry |
| `vr_robot` | `src/vr_robot.c`, `src/vr_ipc.c` | one mobile robot: moves along the segment the brain gives it, every 10 ms |

### What runs on QNX, and where in the code

- **Message passing, the robot loop.** Each robot runs `vr_robot.c` `main`. In every cycle it sends its pose with
  `MsgSend` (`vr_cli_call` in `vr_ipc.c`) to the brain's channel, which the brain opens with `name_attach`
  (`vr_srv_open`).
  - The brain's IPC thread waits in `MsgReceive` (`vr_srv_wait`). It answers in the reply with the robot's next
    path segment (`fill_robot_cmd`, then `MsgReply` in `vr_srv_reply`).
  - Both sides bound every call with `TimerTimeout`: the robot's send/reply wait and the brain's receive.
  - A robot that gets no answer within 30 ms stops itself (the lease, in `vr_robot.c`).
- **Process death.** When a robot process dies, the kernel sends the brain a `_PULSE_CODE_DISCONNECT` pulse
  (handled in `vr_srv_wait`). The brain then:
  - holds the cells the dead robot stands in, so the others drive around them;
  - starts a new robot process (`spawn_robot`, `posix_spawn`).
- **Priorities.** SCHED_FIFO set with `pthread_setschedparam`:
  - robot loops at 20 (`--robot-prio`);
  - the brain's message thread at 21 (`--ipc-prio`);
  - the planner thread at 15 (`--main-prio`);
  - arm control loops at 50 (in `cell/`).
- **Periodic timing.** The robot loop sleeps to an absolute deadline with `clock_nanosleep(..., TIMER_ABSTIME | TIMER_PRECISE)`
  (`VR_SLEEP_FLAGS`, `src/vr_ipc.h`). Each robot starts at a slightly different phase.
- **Restart in place.** A scenario change or a Start over restarts the brain with `execv` (end of `main`). The robot
  processes quit and are started again from the pockets they parked in, so nothing jumps.

`src/vr_ipc.c` also holds a POSIX stand-in (Unix sockets), used only for developing the planner on a PC.

### QNX-specific code, file by file

| file | QNX part | what it does |
|---|---|---|
| `src/vr_ipc.c` lines 43-160 (`#ifdef __QNXNTO__`) | `vr_srv_open` / `vr_srv_wait` / `vr_srv_reply` / `vr_srv_close`, `vr_cli_open` / `vr_cli_call` / `vr_cli_close` | `name_attach`, `MsgReceive` with `TimerTimeout`, `_PULSE_CODE_DISCONNECT` as a death notice, `MsgReply`; client `name_open`, `MsgSend` bounded by `TimerTimeout`. The Linux half (lines 160-) is the PC stand-in only. |
| `src/vr_ipc.h` | `VR_SLEEP_FLAGS` | `TIMER_ABSTIME \| TIMER_PRECISE` for the periodic robot loop on QNX |
| `src/vr_robot.c` `main` | the 100 Hz loop | `clock_nanosleep` to an absolute deadline, `vr_cli_call` each cycle, lease stop after 30 ms without a reply, SCHED_FIFO from `--prio`; with env `VR_ROBOT_STATS_S=N` it prints cycles, cycles a full period late, p99 lateness |
| `src/vr_brain.c` `spawn_robot` | process per robot | `posix_spawn` of `vr_robot`, restart after a death |
| `src/vr_brain.c` `main` | `#ifdef __QNXNTO__` (target name); `pthread_setschedparam` calls | SCHED_FIFO for the message thread (`--ipc-prio`) and planner (`--main-prio`); same calls on Linux, where they need root |
| `src/vr_brain.c` end of `main` | `execv(g_exec_args[0], ...)` | restart in place (scenario change, Start over, restock); robots restart in the pockets they parked in (`vr_brain_pockets.txt`); a robot that was not home gets the free pocket nearest to where it stood |

Everything else (planner `vr_plan.c`, order logic, telemetry) is the same C on QNX and Linux. The fast build (`-DVR_FAST`, Linux only)
replaces the clock (`vr_now_ns`) and steps the robots in-process with `vr_robot_core.c`, the same motion code `vr_robot` runs on QNX.

### Options added Dec 13 (all off or unchanged by default)

`--restock-pct P` (10), `--restock-skus N` (0 off), `--starve-s S` (120), `--restock-finish S` (0 off), `--replenish 0/1` with
`--repl-below N`, `--repl-robots N`, `--repl-dwell S`, `--repl-keep N` (needs a map with a receiving dock `R`), `--carry-orders 0/1`
(a restock carries the open orders; Start over only with `{"cmd":"reset","keep_orders":true}`). Telemetry added: `brain reset` carries
`why` and `starved_s`, then phases `returning`, `done`, `working`; `brain metric` carries `"shift":{lines, problem_shelf, orders,
restocks, kills, epoch}` across restarts; `brain robot_down` carries `detect_ms` only for kills the brain issued (else
`"killed_by":"outside"`); the summary's `plan` carries `fail_why` (no_path, budget, nodes, blocked_in_window, too_long).

## Build

QNX Software Development Platform 8.0, `qcc` with the `gcc_ntox86_64` target:

```
source ~/qnx800/qnxsdp-env.sh
make qnx                  # build/qnx-x86_64/vr_brain, vr_robot
make qnx-aarch64le        # build/qnx-aarch64le/... (Raspberry Pi 4)
make linux test           # PC build for planner development + telemetry size self-test
```

## Run on QNX 8.0

The live floor runs in a QNX 8.0.0 guest (x86_64) under QEMU with KVM: 4 vCPUs, 2 GB.
`tools/run_int1_qnx.sh start`:
1. boots the guest;
2. copies the binaries and floors into it;
3. starts `vr_brain` (which starts the 60 `vr_robot` processes) and the arm processes;
4. restarts the world simulation with the same scenario and seed.

```
MOTION=0 ACCEL=kvm ROBOTS=60 CELLS=8 SCENARIO=ecommerce_large RUN=int1 bash tools/run_int1_qnx.sh start   # stop | status
```

Scenarios: `ecommerce_large`, `car_factory`, `car_lean`, `dense`, `ecommerce` (floors in `scenarios/*.map`, made
with `tools/gen_floor.py`, checked with `check_map`).

## Commands it accepts (UDP JSON on its command port)

| Command | What it does |
|---|---|
| `order` | add an order |
| `rate` | set the order rate |
| `kill` | kill one robot process |
| `person` | a person walks the floor; with no path given, an automatic walk past three arms |
| `scenario` | switch to another floor |
| `skill` / `skill_rollback` | deploy or roll back an arm pick program |
| `retry` | send a tote from the problem shelf back to an arm |
| `reset` | Start over: every robot drives home, then a fresh floor |
| `start` | Start work after a Start over |
| `hold`, `park`, `pause`, `watch`, `cell` | operator controls |

The telemetry kinds it sends are described in `../common/verra.h` and the project contract.

## What we measured, on our software (QNX 8.0 in a KVM guest)

- **Throughput:** 60 robots, 8 arms, 3 outbound docks, 29 minutes on the live floor: 1,216 lines (42 a minute),
  0 contacts, 60 of 60 robots alive the whole time. Smallest distance between robot centres 0.747 m.
- **Robot death:** a robot process killed in traffic is noticed by the brain through the QNX disconnect pulse; the
  other robots go around it and a new robot process takes its place.
- **Person stops:** robots are stopped when a person comes within 1.85 m (1.5 m plus braking room). 0 person-rule violations in every run.
- **Under load:** 16 busy worker processes per vCPU plus a file churner, 5 minutes, 60 robots. Result:
  - 0 contacts (centres closer than 0.70 m) and 0 safety-distance breaks;
  - 79 lines picked;
  - 70 lease stops.
  - This was one recorded run; further runs are listed in the run notes as they are made.
- **Start over:** all 60 robots drive home and none skips. 0 of 60 moved across the restart. About 90 s until all
  were parked on this floor's roads.
- **Problem shelf and retry:** a gear shaft failed at arm 7 with the built-in picker and went to the problem shelf.
  The agents wrote shaft_v7. The tote went back to arm 7 and was picked on the first try with the new program.

## What is simulated

- Robot motion: kinematic, one 0.75 m cell per 0.5 s on the plan; the robot's own loop limits speed, acceleration
  and turn rate.
- The goods, the camera and the grasp physics (`world/`).
- The orders.
- The person.

The robot processes, the arms' control loops and all the messaging are real processes on QNX.

## Known limits

- The smoother motion model (`--motion 1`) is too slow to plan for 60 robots at once on this guest. The floor runs
  `--motion 0`.
- Lease stops: about 80-100 a minute on the live floor; a robot stopping itself is safe. Likely cause, not checked:
  the 4-core host also runs other virtual machines and the hub.
- Start over homing takes about 90 s on these floors, because every robot must reach the one parking strip.
- An empty order tote is taken from the stack beside each outbound dock. A separate empty-tote station
  (`scenarios_v21_with_E/`) is built but not used: it cost 40% of throughput.
