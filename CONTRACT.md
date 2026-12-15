# VERRA contract v2.0 (owner: Fable, session "awsmsp"). Change requests by message; do not edit.

## Layout
common/verra.h   shared C header (this contract in code)        - Fable
brain/           vr_brain, vr_robot, routing, orders, harness    - qnx2
cell/  world/    vr_cell, ladder, grasp net; worldsim            - qnx3
hub/   site/     hub (telemetry, log, browser feed), live page   - qnx4
film/            Blender film from run logs                      - Fable
runs/<run_id>/   one folder per run: telemetry.jsonl, frames/, meta.json
status/<you>.md  your current state, kept current
Every part builds twice from the same source: Linux (gcc, for development) and QNX 8.0 x86_64
(`source ~/qnx800/qnxsdp-env.sh; qcc -Vgcc_ntox86_64 -O2 -Wall -Wextra`), aarch64le too when asked (Pi 4).
C only on the QNX side. Python 3 standard library (+numpy) on the Linux side. No new package installs without asking.

## The floor
Grid of 0.5 m cells, W x H given by the brain in its `map` telemetry (default 64 x 40). Cell types:
'.' floor, '#' rack (storage slot, holds one stock tote), 'C' cell bin dock, 'O' cell order dock,
'M' manual station dock, 'X' outbound dock, 'K' charger/parking, 'W' wall, 'H' walkway the human uses.
3 picking cells (ids 0..2), 1 manual station, 1 outbound. Robots ids 0..N-1. Totes: stock totes ids 1000+,
order totes ids 5000+. SKUs 0..S-1; each stock tote holds items of one SKU (a "kind" of object, see world).
Coordinates in telemetry: metres, x right, y up, floor z = 0; headings radians CCW from +x.

## QNX IPC (native message passing; UNIX datagram sockets with the same structs on Linux)
Server: vr_brain, name_attach "verra/brain". Clients MsgSend one status struct, get one command struct back.
A client that dies is seen by the brain as a disconnect pulse (_PULSE_CODE_DISCONNECT). The brain restarts it.
Structs are in common/verra.h: vr_robot_status/vr_robot_cmd (100 Hz) and vr_cell_status/vr_cell_cmd (10 Hz idle,
on every state change when busy). Cell states: IDLE, BUSY, DONE_OK, DONE_FAIL, NEED_HELP. Brain actions to a cell:
NONE, PICK(task, stock_tote, order_tote, slot), HELP_ANSWER(x,y), TO_MANUAL (give up; brain reroutes the tote).

## Telemetry (everyone -> hub). One JSON object per UDP datagram, <= 1300 bytes, to $VERRA_HUB
(default 127.0.0.1:9310; from a QNX guest the host is 10.0.2.2). Required keys: "t" (sender's CLOCK_MONOTONIC ns),
"src" ("brain" | "robot" | "cell" | "world" | "op"), "k" (kind). The hub stamps "rx" (its own ns) and appends
every line to runs/<run_id>/telemetry.jsonl. Kinds:
  brain map      {w,h,rows:[strings] (may be split: part,parts), cells:[{id,bin:[x,y],order:[x,y],base:[x,y]}],
                  manual:[x,y], outbound:[x,y], target:"qnx-qemu"|"qnx-pi4"|"linux", robots:N}     at start, every 5 s
  brain robots   {r:[[id,x,y,heading,state,tote],...]}   10 Hz, at most 20 robots per datagram (several datagrams)
                  state: 0 idle 1 moving 2 loading 3 waiting 4 charging 5 down 6 stopped_for_person
  brain order    {ev:"new"|"line_assigned"|"line_done"|"line_manual"|"done", order, line, sku, robot, cell}
  brain metric   {lines_done, lines_manual, lines_per_hour, orders_done, robots_alive, restarts, collisions,
                  help_open, layer:[n1,n2,n3,n4], sim_speed}                                   1 Hz
  brain robot_down / robot_up {robot, pid}
  brain person   {x,y}  5 Hz while the human is on the floor; robots within 1.5 m must be state 6
  cell  joints   {cell, q:[yaw,shoulder,elbow,wrist], grip, tool:[x,y,z]}                        30 Hz while moving
  cell  vision   {cell, task, method:"rule"|"net", x,y,z, score, ms, layer}
  cell  pick     {cell, task, ok, layer, item}      layer 1..4 = which ladder layer finished it
  cell  help     {cell, req, task, frame:"frames/<file>.f32", w,h,x0,y0,res}   then  {cell, req, resolved:"human"|"scripted"|"timeout"}
  cell  loop     {cell, ticks, late_us_p50, late_us_p99, late_us_max, missed}                    per finished task
  world bin      {tote, items:[[item,kind,x,y,z,rz,sx,sy,sz],...]}  on every change (poses relative to the tote centre)
  world attach / release {cell, item, tote, slot}
  op    cmd      every command the hub forwarded, as sent (so the log shows who asked for what)
Add keys freely; never rename or remove one without Fable. Unknown kinds must be ignored by every reader.

## Commands (hub -> brain). UDP JSON to $VERRA_CMD (default 127.0.0.1:9311; QEMU hostfwd udp to the guest).
  {"cmd":"order","lines":[sku,...]}      {"cmd":"rate","orders_per_min":n}      {"cmd":"kill","robot":id}
  {"cmd":"help_answer","req":id,"x":m,"y":m}    {"cmd":"person","on":true|false}    {"cmd":"pause","on":bool}
The brain validates everything (ranges, rate limits) and ignores what it does not know. The page never talks to
a robot or a cell directly.

## Cell <-> world (both ends are qnx3's; TCP to $VERRA_WORLD, default 127.0.0.1:9320) - qnx3 defines it in
world/PROTOCOL.md. Must cover: get the camera frame of the tote at a cell, try a grasp at x,y,z (world answers
held or missed), place into an order-tote slot. The world decides physics; the cell never reads item truth.

## Test stubs each builder ships by M1 so the others can develop alone
qnx2: `brain/tools/fake_cells.py` is NOT needed - instead vr_brain has `--fake-cells p_fail` (cells answered inside
      the brain) and `brain/tools/replay.sh` that plays a recorded telemetry file to a hub address.
qnx3: `cell/tools/fake_brain` (C, same IPC) that feeds PICK tasks to vr_cell forever.
qnx4: `hub/tools/gen_telemetry.py` that emits every kind above, valid, at realistic rates.
Dev ports so builders do not collide on one host: qnx2 94xx, qnx3 95xx, qnx4 96xx (hub+10, cmd+11, world+20).
Integration uses 93xx and is run by Fable.

## Your QNX VM
Make your own QNX 8.0 image with `mkqnximage` and boot it with `brain/tools/vm_boot.sh` or `brain/tools/run_int1_qnx.sh`;
all paths are settings (VERRA_QNX_IMG, VERRA_VM_KEY, VERRA_QEMU). See docs/QNX_BUILD_AND_RUN.md.

## v1.1 additions (Dec 12 23:00 PST; answers to the builders' questions; nothing renamed or removed)
- Arm geometry and the joint convention are in verra.h (VR_ARM_*). Cell frame: origin at the arm base on the floor,
  z up; the map gives each cell's base position, and cell-frame axes are parallel to the floor axes.
- SKUs: VR_SKUS = 24, fixed. `brain map` also carries "skus":24. The world owns what a SKU looks like and emits
  `world skus {skus:[{sku,kind,name,shape}]}` at start and every 5 s (shape: "box"|"cyl"|"pouch"|... for drawing).
- Run folder: the HUB creates the run id (YYYYMMDD-HHMMSS[-label], `--run-id` to override), makes runs/<run_id>/ and
  points the symlink runs/current at it. Everything on the Linux side writes under $VERRA_RUN
  (default <repo>/runs/current). QNX guests never write run files.
- Camera frames (.f32): written by WORLDSIM (Linux side). The cell asks the world to save the frame it wants help
  with (a world protocol request that returns the file name); the cell then sends `cell help` with that name.
  File: $VERRA_RUN/frames/<name>.f32, row-major float32, w*h values, HEIGHT in metres in the cell frame (z up,
  not depth). Row j is y increasing. Pixel (i,j) centre = (x0 + (i+0.5)*res, y0 + (j+0.5)*res), cell-frame metres.
  `cell help` also carries "zfloor" (tote floor height) and "zmax" for colouring. help_answer x,y: cell-frame metres.
- The cell may learn an item id only from the world's reply to a grasp that held (after the pick). That is allowed.
- Scripted operator (unattended runs): a standalone Linux tool, cell/tools/scripted_operator.py (qnx3), that follows
  $VERRA_RUN/telemetry.jsonl, and answers open help requests by sending {"cmd":"help_answer",...,"by":"scripted"}
  to the HUB's command input (HTTP POST, qnx4 gives the URL) so it is logged like a human's click. `cell help`
  resolved carries "human"|"scripted"|"timeout" from that "by" field (brain passes "by" through in telemetry
  `brain help_answer {req,by}`).
- Person: {"cmd":"person","on":bool,"x":m,"y":m} - x,y optional floor metres. The brain owns the human: it walks
  them along the 'H' walkway; with x,y it walks them to the nearest walkway point to that target.
- Item poses in `world bin` are relative to the tote centre; where a tote is comes from the brain:
  `brain totes {t:[[tote,x,y,where,sku],...]}` on change and every 5 s (chunked like robots),
  where: 0 rack 1 on robot (x = robot id) 2 cell bin dock 3 cell order dock 4 manual 5 outbound.
- Submission needs (from a competitor's reading of the rules, NOT CHECKED on Devpost): public open-source repo,
  toolchain/build instructions, public YouTube demo under 3 minutes. Every builder keeps a README.md in their dir
  with exact build + run commands for Linux and QNX.

## v1.2 rulings (Dec 12 23:20 PST; clarifications only)
- Grid: rows[0] is the BOTTOM row (y from 0 to 0.5 m). Grid cell (col i, row j) is the square
  [i*0.5,(i+1)*0.5] x [j*0.5,(j+1)*0.5] m; a robot standing "in" a cell is at its centre ((i+0.5)*0.5, (j+0.5)*0.5).
- Split map: every part carries w, h, part (0-based), parts and its slice of rows; all other map keys are in part 0
  only. Readers concatenate rows in part order and merge keys. A map is complete when all parts of one send arrived
  (parts of one send share the same "t").
- Frames (.f32): little-endian float32, HEIGHT in metres (z up), never depth; NaN = no return. Pixel (px,py) centre
  = (x0+(px+0.5)*res, y0+(py+0.5)*res) in the cell frame; py grows with +y (so draw row 0 at the bottom).
  help_answer x,y are in that same cell frame.
- `op cmd` shape: {"t","src":"op","k":"cmd","sent":{the exact object forwarded},"by":"visitor:<salted ip hash>" |
  "operator" | "scripted" | "hub-timer"}. No raw IPs anywhere in a run folder.
- Visitors may send order, kill, person, help_answer. pause and rate are operator-only (local address). The hub
  turns the person off 45 s after a visitor turned it on. The brain still validates and rate-limits on its own.

## v1.3 scenarios and control specs (Dec 12 23:45 PST)
- Scenarios (same names everywhere): "ecommerce" (default; fulfilment floor, consumer goods), "car_factory"
  (line-side kitting: racks of parts totes, cells pick parts into kit totes that robots take to the assembly line
  dock; items are car parts), "dense" (same goods as ecommerce, tighter aisles, more racks). Never use a real
  company's name or branding on anything visible.
- New command: {"cmd":"scenario","name":..., "robots":N, "seed":S, "specs":{...}} - restarts the run with that
  floor, fleet size, item seed and specs. The hub sends the same object to the brain (cmd port) and to worldsim
  ($VERRA_WORLD_CTL, UDP JSON, default 127.0.0.1:9321), then starts a new run folder. Visitors may send it, but
  the hub allows one scenario change per 120 s globally and shows the cooldown; operator has no cooldown.
- Specs a user may set (brain validates and clamps; all others are fixed and shown read-only):
    robot_speed 0.5..3.0 m/s (default 1.5)   robot_accel 0.3..2.0 m/s2 (1.0)   robots 4..200 (53)
    arm_speed 0.5..2.5 m/s (1.8)             stop_radius 1.0..3.0 m (1.5)       orders_per_min 0..600 (30)
    help_timeout 5..60 s (20)                grasp "rule"|"net" (net once M3 lands, rule before)
  Read-only, shown: robot loop 100 Hz, arm loop 1000 Hz, grid 0.5 m, cells 3.
- `brain map` also carries "scenario", "seed" and "specs" (the values in force after clamping), and the metric
  line carries the assumptions needed to read lines/hour (robot_speed, arm_speed, robots).
- Files: brain/scenarios/<name>.map (qnx2: the floor), world/scenarios/<name>.json (qnx3: SKU -> kinds, tote
  fill rules). `world skus` reports the active scenario's goods.
- car_factory goods (qnx3 defines the shapes): bracket, bolt box, sensor module, hose coil, brake pad, small
  casting, plus two awkward ones. None of them is ever used for training: the car parts are a second
  never-seen set for the grasp numbers.

- `brain map` also carries "fixed":{"robot_loop_hz":100,"arm_loop_hz":1000,"grid_m":0.5,"cells":3} (v1.3a, asked by qnx4) so read-only values on the page come from telemetry.

## v1.4 rulings (Dec 13 00:40 PST; from qnx3's M1 report)
- `cell help` resolved values are "answered" | "timeout" | "manual" (the cell cannot know who answered). Who
  answered is `brain help_answer {req,by}`; the hub joins the two for the page and the log.
- Tote -> SKU is a fixed rule everyone uses: sku = (tote - 1000) % 24. The brain's inventory follows it.
- Linux builds: the brain binds the UNIX socket $VERRA_BRAIN_SOCK (default /tmp/verra-brain.sock); clients use it.
- A missed grasp tells the cell only "missed" (a vacuum gauge does not know why). The reason goes to telemetry as
  `world miss {cell, task, reason}` for the page, the log and the film.
- The control grasp rule is the one in cell/src/grasp.c (seed >= 10 mm and patch >= 8 mm above the tote floor, no
  12-patch cap). The older cell rule had a floor bug on noisy frames and is retired.

## v1.5 fully automated by default (Dec 13 01:20 PST; owner: "the warehouse is fully automated.")
- The default run has NO human in it. The ladder becomes all-robot:
    L1 best grasp (suction)  ->  L2 next candidate on another patch (max 2)
    L3 tool change: the arm swaps the suction cup for a two-finger gripper and grasps (for what suction cannot
       seal on: shafts, coils, crumpled bags)
    L4 the cell nudges/stirs the tote contents with the tool, takes a new camera frame and starts again at L1 (once)
  A line that still fails is an EXCEPTION: the brain parks that tote on an exception shelf (map char 'M' keeps its
  place and is labelled "exceptions"), counts it, and carries on. Exceptions are shown honestly; nothing is hidden.
- "Ask a human" still exists as an opt-in spec, "human_assist": false by default. When on, a help request is
  inserted before the exception (the page's help panel). The scripted operator is used only when human_assist is on.
- Telemetry: `cell pick` layer stays 1..4 with the meanings above; add "tool":"suction"|"fingers"; a failed line is
  `brain order {ev:"line_exception"}` (line_manual is kept as an alias for readers). metric adds "exceptions".
- The person-on-the-floor control stays (a technician may walk in; robots near them stop), off by default.
- World: a two-finger grasp verdict (opening width, two opposing contact points, clearance for the fingers) and a
  "nudge" action that perturbs item poses, both in world/PROTOCOL.md.

## v1.6 the engineer agent (Dec 13 02:00 PST; owner: "from design to pick fully automated, agents write code on
## the fly to adapt to changing circumstance, qnx code" and "they'd be claude opus 5.5 cli")
Full design: agent/AGENT.md. The short contract:
- The agent is Claude Opus 5.5 run headless by the harness (`claude -p`) on the main workstation, with the owner's
  own CLI login. No credentials on the simulation host. It can read/write only its sandbox and call ONE command, the gate.
- It writes application-layer code only, in two forms:
  1. a FLOOR: brain/scenarios/<name>.map + specs, from a plain-language brief (design);
  2. a SKILL: one C file, skills/<kind>_v<N>.c, against common/verra_skill.h - how to pick one kind of item
     (which tool, which grasp points in what order, approach speed, press depth, dwell) (adaptation).
- The fence (fixed code the agent cannot change; it is never regenerated at run time):
  * a skill runs as its OWN QNX process, `vr_skill`, lower priority than the arm loop, as an unprivileged user,
    with no file, network or spawn access (checked at build: it may link only verra_skill.h symbols);
  * vr_cell asks it for a plan by message and waits at most 50 ms; late, crashed or out-of-range answers are
    thrown away and the built-in chooser is used; every proposed point, speed and depth is clamped to the cell's
    limits before the arm loop sees it; the arm loop, limits and stop rule never run generated code;
  * three strikes (crash / late / out of range) and the brain rolls the skill back to the previous version.
- The gate (`agent/gate.sh <file>`): compiles with gcc and qcc at -Wall -Wextra -Werror, checks the symbol list,
  runs the skill in the simulator on fixed gate seeds against the current skill, and passes only if it is not
  worse on success rate, has zero limit violations and zero timeouts. Only the harness deploys, only after a pass.
  The numbers we report come from a separate run on seeds the gate never used, against the no-agent control.
- The trigger: the brain raises `brain adapt {kind, sku, reason, exceptions, picks}` when a kind's exception
  rate passes a threshold over a window (for example a new item kind arrives). The harness answers it.
- Telemetry (src "agent", written by the harness through the hub): `agent start {job, kind|brief}`,
  `agent gate {job, try, pass, why, rate_new, rate_old}`, `agent deploy {job, skill, version, sha256, lines}`,
  `agent rollback {skill, version, why}`. `cell pick` adds "skill":"<name>_v<N>"|"builtin".
- Who triggers it: the operator only. Visitors watch it happen (and replays of it); they cannot start agent runs.
- Words we may use: "AI writes the pick program; QNX fences it." Words we may not use: that any code here is
  human-written or certified. This whole project is written by AI agents under one person's direction; say so.

- v1.6a fix (my error, caught by qnx4): the tote list in `brain totes` goes under the key "totes", not "t" ("t" is always the sender clock in ns): {"t":<ns>,"src":"brain","k":"totes","totes":[[tote,x,y,where,sku],...]}. Likewise the robot list stays under "r". No kind may reuse "t", "src", "k" or "rx" for payload.

## v1.7 cells are a spec (Dec 13 03:10 PST; qnx2 measured that cells bind throughput at 53 robots)
- "cells" is user-settable 1..8 (VR_MAX_CELLS), default 3 for ecommerce and car_factory, 6 for dense. It moves from "fixed" to "specs". Every floor file provides 8 cell positions; the brain uses the first N. The brain spawns nothing for cells: the cell launcher (qnx3) starts N vr_cell processes, and a scenario change with a different N restarts them (the hub sends the scenario object to worldsim control as before; qnx3 run script watches it).
- The page draws N cells and N cell cards from the map.

## v1.8 focus view: click a robot or a cell, see its QNX code and its reasoning live (Dec 13 03:40 PST; owner:
## "want focus view on click on a robot, can see its qnx lines of codes and thinking live")
- Reasoning ("thinking") is the real decision the code just made, said in one plain sentence, emitted by the code
  that made it. Never invented by the page.
    brain trace {robot, ev, why, ...}   on every decision about a robot: assigned ("line 3 of order 12: nearest
        idle robot, 14.5 m"), route ("to rack 1482: 31 cells, waits 0.4 s at (22,7) for robot 5"), replan ("cell
        (12,7) reserved by robot 3"), wait ("lane to cell 1 is full, 2 ahead"), load/unload, stop ("person at
        1.2 m"), down/restart ("disconnect pulse after the kill; restarting"), exception.
    brain route {robot, path:[[x,y],...], t:[...optional per-point times]}   on every new plan (for drawing).
    cell trace {cell, task, ev, why, ...}   frame taken, candidates found (n, best scores), chosen ("net 0.91
        on the flat top; rule2 agreed"), each try and its result, ladder step, tool change, nudge, skill asked /
        answered in N ms / struck, exception.
  Trace lines are events, not a stream: a few per second per robot at most. Keep "why" under 120 characters.
- Watch: {"cmd":"watch","robot":id} or {"cmd":"watch","cell":id} (and "off"). For a watched robot the brain adds
  `brain watch {robot, status:{the vr_robot_status_t it last received}, cmd:{the vr_robot_cmd_t it replied},
  late_us, msgs}` at 10 Hz - the actual QNX messages between that robot process and the brain. For a watched cell
  the cell adds `cell watch {cell, status:{...}, cmd:{...}, loop:{late_us_p50,p99,max} live}` at 10 Hz. At most 4
  watches at once (the hub arbitrates and drops the oldest); a watch ends 60 s after the last viewer stops asking.
- Code: the page shows the real source of the process in focus, read-only, from an allowlist the hub serves
  (brain/src/vr_robot.c, the brain's robot-handling files, cell/src/*.c, common/*.h, and a deployed skill file).
  Source files mark their regions with comments  /*@region NAME*/ ... /*@end*/  and every trace/state line may
  carry "region":"NAME"; the page scrolls to and highlights that region. A region highlight means "this is the
  code that handles what the robot is doing now" - say so on the page; it is not a line-by-line debugger.
  (No function-level tracing inside the 100 Hz / 1 kHz loops: nothing may slow them.)
- Focus view on the page: camera follows the robot or frames the cell; its planned path drawn on the floor;
  panels: what it is doing and why (trace, newest first), the QNX messages (watch), the code with the live
  region, its lateness. Works in live and in replay (traces are in the log; watch lines only if someone watched).

- v1.8a: `cell watch` is always on, 10 Hz per cell (qnx3: guests cannot take control messages from the host without extra forwards; VERRA_WATCH=0 turns it off). The hub forwards to viewers only the cell being watched. `cell pick` also carries "target":"qnx"|"linux".

- v1.8b: the watch command is {"cmd":"watch","robot":id,"on":true|false} (or "cell":id). The brain must read "on" (missing = true) and also accept the older {"cmd":"watch","off":id}.

## v1.9 (Dec 13 01:50 PST)
- vr_cell_cmd_t gains char skill[24] (PICK: the skill to ask for this line, "" = built-in). Brain and cells must be rebuilt together; the brain also emits `brain skill {kind, skus:[..], name, version}` when the table changes and every 5 s.
- {"cmd":"skill","kind":K,"name":"K_vN"} (operator only) sets it; "name":"" returns to built-in. Three strikes reported by a cell (`cell skill {ev:"rollback"}`) make the brain fall back to the previous name and emit `brain skill` with "rollback":true.
- Reactive separation (qnx2): the brain stops a robot whose reported pose comes within a safety distance of another robot ahead of it, independent of the plan, same machinery as the person stop; stops are counted in the metric as "sep_stops". Zero contacts must hold even when status messages arrive late.

- v1.9a: map.cells (base, bin, order) is the one source of truth for where a cell picks and places. Offsets in the cell frame are the same for every cell: bin dock (-0.50,-0.50), order dock (+0.50,-0.50). check_feed.py flags a release more than 0.3 m from the map order dock.

## v2.0 one physical scale (Dec 13 03:30 PST; owner: "in 3d totes seem to merge into each other on the sides")
The 0.5 m grid was smaller than the things standing on it (stock tote 0.60 x 0.40 m, robot body 0.80 x 0.62 m), so
neighbours overlapped. From now on every object fits its grid cell:
- Grid: VR_CELL_M = 0.75 m (verra.h). Floors keep their cell counts (64 x 40 cells = 48 x 30 m; dense 96 x 48 = 72 x 36 m).
  map.fixed.grid_m reports it; nobody hard-codes 0.5.
- Robot body: 0.70 x 0.55 m footprint (the page scales robot.glb to that). It carries one tote, long side along travel.
- Totes: stock tote interior 0.60 x 0.40 x 0.20 m, order tote 0.40 x 0.30 x 0.20 m, as worldsim already has them
  (`world skus`.tote / order_tote). Rack slots are one grid cell and hold a stock tote at full size.
- Picking arm: the base stands on the line between its two dock cells, 0.50 m behind their centres. In the cell
  frame the bin dock centre is (-0.375, -0.50) and the order dock centre is (+0.375, -0.50); tool dock unchanged at
  (0, +0.45). map.cells[i].base / bin / order carry these in floor metres (base is not a cell centre).
- Minimum centre distance between two robots: one grid cell (0.75 m); the separation layer uses metres, not cells.
- Speeds, accelerations and the 1.5 m person radius stay in metres and do not change.

- v2.0a heights: a robot is 0.30 m tall; a tote riding it has its inner floor at z = 0.32 m and its rim at 0.52 m (stock and order totes alike, at the docks too, because totes stay on their robots). worldsim uses zfloor 0.32 for every tote at a cell and reports it in `world skus` as "zfloor"; the cell program heights follow.

## v2.1 (Dec 13, Fable) - owner: nothing appears from nowhere; visible shelf pickup; short arm queues
- Grid char 'E' = empty-order-tote station (a dock with its own lane, like 'X'). Map file line `empties x y`; map part 0 field "empties":[x,y]. Order robot cycle: fetch an empty at E -> arm order dock -> outbound belt -> E. No order tote is created anywhere else.
- `brain load`: dir "on"/"off" at the START of a 2.0 s stationary dwell, then dir "loaded"/"unloaded" at its end (same robot, tote, x, y). Applies at shelf slots, E and outbound docks.
- Robots back out of dead ends (reversal > 135 deg is driven backwards, heading kept). `brain robots` carries "rev":true while reversing. `brain safety` adds "rack_turns" (turns > 30 deg inside '#') and "pocket_turns" (inside 'K'); rack_turns target 0.
- Arm queue: pull model, --cell-cap (dock + waiting + on the way); robots stand only on the dock cell and one cell behind it; early arrivals wait in a pocket.
- Release stagger: at most one robot leaves parking every 0.5 s.
- Tool rack: VR_TOOL_RACK (0.00, +0.45, 0.45) m in the cell frame, swap dwell VR_TOOL_SWAP_S 2.5 s; `cell tool` carries "rack":[x,y,z],"swap_s". `cell vision` carries "cand":[[x,y,score],...] top 8. `world miss` carries "why" in plain words (the simulator's verdict; the cell itself never knows why a grasp missed).
- Contact: `brain collision {a,b,d,xa,ya,xb,yb}` fires when two robot centres come within 0.70 m (rule is 0.75). Only d below the drawn sizes (0.634 robot, 0.656 with a tote) is bodies touching; pages and film must say "safety distance broken" for the rest.
- `{"cmd":"reset"}`: physical return to parking (30 s max), then totes/orders/counters reset, `brain reset {epoch,by}`, ignored within 60 s; the world resets tote contents on it. Stock is finite: `brain totes` rows carry stock; no silent refill.

## v2.2 (Dec 13 evening, Fable) - the arm
Owner: "the arm, i want this one https://github.com/qnx/Baby-Robot-Arm-with-Gamepad-Control to be the one used not our own", "made bigger of course and adapted to our purpose"; then, to qnx4, yes to keeping our arm's look with that arm's innards.
- The arm has the joint layout of the QNX Baby Robot Arm, scaled 6.25x, driven by our own control software (we do not run that repository's controller; no file of it is in our tree). Joint telemetry: six values: base yaw, shoulder pitch, elbow pitch, wrist pitch, wrist roll (rad), gripper opening (m); "arm":"baby_x6.25".
- Numbers (cell/src/arm.c, sources in cell/BABY_ARM.md): shoulder axis 0.6019 m above the base plate and 0.0869 m behind the yaw axis; upper arm 0.750 m; forearm 0.5632 m; wrist-pitch axis to tool tip 0.25 m on our quick-change flange (tool at 90 degrees to the wrist; the suction cup is our second tool). Limits: yaw +-2.356 around facing the docks (-y), shoulder +-2.356, elbow 0..2.356, wrist pitch and roll +-1.5708, each with a 0.035 rad margin.
- Docks in the cell frame: bin (-0.375, -0.70), order (+0.375, -0.70); order slot origin (0.255, -0.760, 0.320). On the floor the robots' dock cells do not move: the arm base stands 0.20 m further back; `brain map` cells carry "arm_base":[x,y].
- HOME (0, -0.55, 0.85), VIA (0, -0.65, 0.80), tool rack (0.00, -0.45, 0.50) between the docks.
- Swing rule: beyond 1.0 m from the base and outside its dock zones (tote footprints + 25 mm) the arm stays above 0.75 m; `cell pick` carries swing_viol, run_fail, reach_lost.
- Servo output for the real arm's PCA9685 board: `--servo-out [dry]`, off by default, not tested on hardware.
