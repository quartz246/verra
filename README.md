# Verra: a warehouse that runs on QNX

Verra is a robot warehouse controlled by software that runs on **QNX 8.0**. On the live floor it all runs on one
**Raspberry Pi 5**:
- a **brain** that takes orders, plans every robot's route and keeps people safe;
- **one QNX process per mobile robot** (60 on the live floor);
- **one QNX process per picking arm** (8), including the arm's vision: it finds the grasp point in each camera picture.

When an arm can't pick an item, the tote goes to a problem shelf. AI agents then write a new pick program in C for that
kind of item, test it against the current one, and deploy it to the running QNX floor. A fence keeps that new program
from harming the arm.

**What is real and what is simulated.** Real: the control software above, running as QNX processes and talking by QNX
native message passing. Simulated: the robot bodies, the camera pictures, the items and the rules they follow (a rules-based model, not a physics engine)
(`world/worldsim.py`). There is no physical robot or arm.

## Who it's for

Mid-size e-commerce and parts warehouses that want goods-to-person robots without a team of integration engineers.
Two things hurt them today:
- **Items an arm can't pick.** Mixed totes always hold some item a picking arm fails on. Those go to a manual
  station, and teaching the arm a new kind of item takes an engineer's time.
- **One fault stops everything.** In a monolithic control program one crash or stuck component can halt the floor.

Verra answers both:
- **Isolation.** Every robot and every arm is its own QNX process. When one crashes, the kernel tells the brain at once,
  the area is held, and a new process takes over the same robot. The rest of the floor never stops. You can try it live:
  "Stop a robot in traffic".
- **Safety.** Any robot within 1.5 m of a person on the floor stops until the person moves away.
- **Self-fixing picking.** When a kind of item keeps failing, AI agents write a new pick program in C, prove it beats
  the current one on the same simulated totes, and deploy it to the running QNX floor, behind a fence that switches it
  off after three bad answers. No engineer, no stop.

One Raspberry Pi 5 runs the whole floor's control system in the live demo: the brain plus a real-time control process
for each of the 60 robots and 8 arms. On a real floor each robot's process moves to the robot's own board; the messages
stay the same.

## Ready for real arms

Each arm's process already contains the code to drive the servos of **QNX's own Baby Robot Arm** (a PCA9685 servo board over I2C, 50 Hz,
`cell/src/servo_out.c`). With `--servo-out dry` it computes the six servo pulses live and sends them in its telemetry;
the page shows them on each arm's card. With `--servo-out` and the board on the Pi's I2C bus, the same pulses drive the
servos. We haven't connected a real arm yet.

---

A browser page shows the floor live in 3D. Visitors can send an order, stop a robot, walk onto the floor, and watch
every process, chart and agent thread.

---

## How it fits together

```mermaid
flowchart LR
  subgraph PI["Raspberry Pi 5 - QNX 8.0"]
    B["vr_brain<br/>orders, routes, safety,<br/>restarts"]
    R["vr_robot x 60<br/>one process per robot,<br/>100 Hz loop"]
    C["vr_cell x 8<br/>one process per arm:<br/>pick ladder, vision,<br/>1 kHz arm loop"]
    S["skill runners<br/>agent-written pick<br/>programs, one process each"]
    R <-->|"MsgSend / MsgReply: pose in, next path segment out"| B
    C <-->|"MsgSend / MsgReply: pick tasks and results"| B
    C <-->|"MsgSend, 50 ms budget, every answer checked"| S
  end

  subgraph HOST["Linux host"]
    W["worldsim<br/>totes, items, camera<br/>pictures, rules"]
    H["hub<br/>telemetry, run recordings,<br/>live feed, command checks"]
    G["gate<br/>the only path for<br/>visitor actions to the Pi"]
    A["AI agents<br/>write and test<br/>new pick programs"]
  end

  P["Browser<br/>live page: 3D floor,<br/>Analyze, Engineer, Brain"]

  C <-->|"TCP: camera frame, try grasp, place"| W
  B -->|"UDP JSON telemetry"| H
  C -->|"UDP JSON telemetry"| H
  W -->|"UDP JSON telemetry"| H
  H -->|"server-sent events"| P
  P -->|"orders, stop a robot, person on floor"| H
  H -->|"checked commands, UDP"| B
  P -->|"ask the agents to fix a tote"| G
  G --> A
  A -->|"new skill binary, after it passes the test"| S
```

- **Inside QNX** everything talks by native message passing. A robot or arm sends its status with `MsgSend`, and the
  brain's reply is its next command. The brain finds its clients with `name_attach("verra/brain")`.
- **Out of QNX** the processes send one JSON line per UDP datagram to the hub. The hub saves every line to
  `runs/<run>/telemetry.jsonl` and streams the live state to the page. Any recording can be replayed in the same page.
- **Into QNX** goes only what the brain accepts: the hub checks and rate-limits every visitor command, and the brain
  checks it again. The page never talks to a robot or an arm directly.

---

## One order, end to end

```mermaid
sequenceDiagram
  autonumber
  participant V as Visitor (page)
  participant H as Hub
  participant B as vr_brain
  participant R as vr_robot
  participant C as vr_cell (arm)
  participant W as worldsim

  V->>H: Send an order
  H->>B: order command (checked, rate-limited)
  B->>B: pick the nearest free robot, plan a route<br/>(no two robots in one cell at the same time)
  B-->>R: reply to its next MsgSend: path to the rack
  R->>B: pose every 10 ms while it drives
  Note over R: lifts the stock tote, drives to the arm's dock
  B-->>C: PICK(task, stock tote, order tote, slot)
  C->>W: camera frame of the tote
  W-->>C: height map
  C->>C: vision: choose a grasp point and tool
  C->>W: try the grasp
  W-->>C: held or missed
  C->>W: place into the order tote
  C->>B: DONE_OK
  B-->>R: take the tote back to the rack
  Note over B: last line picked: the order tote goes to shipping
  B->>H: order done, then shipped
  H-->>V: the camera follows the order: shelf, arm, shipping
```

---

## When an arm can't pick an item: the pick ladder and the agents

```mermaid
flowchart TD
  T["Tote arrives at the arm"] --> L1["1. Suction at the best spot<br/>the vision finds"]
  L1 -->|missed| L2["2. Other spots<br/>(up to 2 more)"]
  L2 -->|missed| L3["3. Tool change to two fingers<br/>(up to 2 tries)"]
  L3 -->|missed| L4["4. Nudge the pile, new picture,<br/>one more pass"]
  L4 -->|missed| PS["Problem shelf"]
  L1 -->|held| OK["Item placed in the order tote"]
  L2 -->|held| OK
  L3 -->|held| OK
  L4 -->|held| OK

  PS --> AG["AI agents get what a field engineer would:<br/>camera frames, the pick log, the current program"]
  AG --> WR["Write a pick program in C<br/>for that kind of item"]
  WR --> GT{"Test: new program vs current one<br/>on the same simulated totes"}
  GT -->|"not better"| WR
  GT -->|"better, clear margin"| DP["Build for QNX, deploy to the<br/>running floor as its own process"]
  DP --> USE["The arm asks that program<br/>for its next pick of this kind"]
  USE --> FN{"Fence: 50 ms budget,<br/>every attempt checked"}
  FN -->|"good answer"| OK
  FN -->|"late, crashed or bad answer"| ST["Strike: the built-in chooser picks instead;<br/>3 strikes switch the program off"]
```

A pick program (a "skill") is one small C function, `skill_plan()`. It gets the tote's height map and the built-in
chooser's candidates, and returns up to six attempts (tool, position, angle, speed, press). It runs in its own
process, so a program that hangs or crashes can't stop the arm. See `skills/README.md` and `cell/README.md`.

---

## When a robot process dies

```mermaid
sequenceDiagram
  participant R as vr_robot 17
  participant K as QNX kernel
  participant B as vr_brain
  participant O as other robots

  R--xK: process dies (killed, or crashes)
  K->>B: _PULSE_CODE_DISCONNECT
  B->>B: hold the cells robot 17 stands in
  B-->>O: new routes around those cells
  B->>R: posix_spawn a new vr_robot 17
  R->>B: first MsgSend: back on the floor
  B-->>O: cells released
```

Robots also protect themselves. A robot that gets no reply from the brain within its lease stops where it is. Any
robot within 1.5 m of a person on the floor is stopped until the person moves away.

---

## What's in this repository

| Folder | What it holds |
|---|---|
| `common/` | `verra.h`: the shared message structs (the contract in code), `verra_skill.h`: the pick-program interface |
| `brain/` | `vr_brain` (orders, dispatch, route planning, safety, restarts) and `vr_robot` (one robot), floor layouts in `scenarios/` |
| `cell/` | `vr_cell` (one picking arm): pick ladder, grasp chooser and its trained net, 1 kHz arm loop, skill fence; tools for tests and deploys |
| `skills/` | the pick programs the agents wrote, one `.c` file per version, with their history |
| `agent/` | the agent harness: briefs, the test gate, the self-improvement rounds and their results |
| `gate/` | `gate.py`: the only path from a visitor's click to the Pi floor (strict limits, no free text) |
| `world/` | `worldsim.py`: the simulated world (totes, items, camera pictures, grasp rules) and its protocol |
| `hub/` | `hub.py`: telemetry intake, run recordings, live feed and replay; read-only capture server for film frames |
| `site/` | the live page: 3D floor (three.js), Analyze charts, Engineer (arms, problem shelf, agent threads), Brain tab |
| `film/` | Blender scripts that make the 3D models the page uses (`models_v2.py`, `build.py`, `export_glb.py`) |
| `CONTRACT.md` | the full message and telemetry contract between all parts |
| `docs/` | `QNX_BUILD_AND_RUN.md`: QNX version, targets, toolchain, image and run steps |

## Test

```sh
tests/floor_test.sh      # Linux, about 2 minutes: a 12-robot floor with stand-in arms; one robot process is killed half way
```
It checks that orders get picked, that there are no collisions and no person-rule violations, and that the killed robot
was restarted.

## Learn from it

- [Codelab: keep a robot fleet running when a robot process crashes](docs/codelab-restart-crashed-processes.md):
  `name_attach`, bounded `MsgSend`, the disconnect pulse and `posix_spawn`, with Verra's own code.

## Build

The C parts build twice from the same source: Linux (gcc) for development, and QNX 8.0 with `qcc` from QNX SDP 8.0.
Full steps for a QNX 8.0 virtual machine and a Raspberry Pi 5, including how to make your own QNX image:
[`docs/QNX_BUILD_AND_RUN.md`](docs/QNX_BUILD_AND_RUN.md).

```sh
# Linux
make -C brain linux
make -C cell

# QNX 8.0 (needs the QNX SDP)
source ~/qnx800/qnxsdp-env.sh
make -C brain qnx            # x86_64
make -C brain qnx-aarch64le  # Raspberry Pi
make -C cell qnx
make -C cell qnx-arm
```

## Run (development, on one Linux machine)

```sh
python3 world/worldsim.py --scenario ecommerce_large --seed 1 --hub 127.0.0.1:9610 &   # the simulated world
python3 -I hub/hub.py --bind 127.0.0.1 --http-port 9600 --udp-port 9610 &   # the hub and the page
brain/build/linux/vr_brain --robots 12 --cells 3 --scenario ecommerce_large \
    --map brain/scenarios/ecommerce_large.map --hub 127.0.0.1:9610 &
# then one vr_cell per arm (see cell/README.md), and open http://127.0.0.1:9600/
```

On QNX the same binaries run on the target: the brain starts and restarts the robot processes itself, and each
arm is started as its own `vr_cell` process. See `brain/README.md`, `cell/README.md` and `cell/PI5.md`.

## Licence

Apache License 2.0, see [`LICENSE`](LICENSE). Third-party files keep their own licences: three.js
(`site/vendor/three-0.170.0/LICENSE`, MIT) and IBM Plex (`site/vendor/plex/LICENSE-*`, SIL Open Font License 1.1).
The arm's joint layout follows the QNX Baby Robot Arm (Apache-2.0); see `cell/BABY_ARM.md`. The 3D models are made by
our own Blender scripts in `film/`.

---

Built with AI coding agents under the direction of Abdal Hassani, for the QNX hackathon.
