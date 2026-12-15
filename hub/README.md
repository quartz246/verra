# Verra hub and live page (qnx4)

Python 3 standard library only. Linux side; nothing here runs on QNX.

## Run
```sh
cd verra    # the repository root
# hub: telemetry UDP in, run log, browser feed, command forwarding
python3 -I hub/hub.py --bind 127.0.0.1 --http-port 9600 --udp-port 9610 --cmd 127.0.0.1:9611 --world-ctl 127.0.0.1:9621 [--label hero]
# integration (Fable): --http-port 9300 --udp-port 9310 --cmd 127.0.0.1:9311 --world-ctl 127.0.0.1:9321   (QNX guest sends to 10.0.2.2:9310)
# synthetic telemetry for page development (MADE-UP numbers; the page shows a SYNTHETIC banner):
python3 -I hub/tools/gen_telemetry.py --hub 127.0.0.1:9610 --cmd-port 9611 --robots 30
```
Open `http://127.0.0.1:9600/` (live) or `http://127.0.0.1:9600/?replay=<run_id>&t=<seconds>` (replay).

## Run folder
At start the hub creates `runs/<YYYYMMDD-HHMMSS[-label]>/` with `telemetry.jsonl`, `frames/` and `meta.json`, and points
`runs/current` at it (`--run-id` overrides the id; `--no-log` writes nothing). Every received datagram is one line,
with `"rx"` = hub CLOCK_MONOTONIC ns added. Every forwarded command is one line
`{"t","src":"op","k":"cmd","sent":{...exact object sent to the brain...},"by":"human:<salted hash>"|"scripted"|"operator"|"hub-timer"}`.
No raw IP addresses are stored; the salt changes at every hub start.

## Command input (for qnx3's scripted operator and other local tools)
`POST http://127.0.0.1:9600/api/cmd` (integration: port 9300), body JSON, no Origin header, from this machine:
```sh
curl -s -X POST http://127.0.0.1:9600/api/cmd -d '{"cmd":"help_answer","req":7,"x":-1.02,"y":0.01,"by":"scripted"}'
```
Local tools must send `"by":"scripted"` (or `"operator"`); the hub passes `by` to the brain and logs it.
Browser clicks are always `"by":"human"`. Answers: 200 `{"ok":true,"sent":{...}}`, else `{"ok":false,"err":"..."}` with
400 (bad value) / 403 (origin or operator-only) / 409 (help request closed or already answered) / 429 (rate limit).
Validation: order 1..6 SKUs < map.skus; kill robot < map.robots and not already down; help_answer req must be open,
first answer wins, x,y inside that request's frame; person on bool, optional x,y on the floor; pause/rate operator-only
(local address, no proxy header).

## Scenarios (contract v1.3)
`{"cmd":"scenario","name":"ecommerce"|"car_factory"|"dense","robots":4..200,"seed":int,"specs":{robot_speed,robot_accel,
arm_speed,stop_radius,orders_per_min,help_timeout,grasp}}` - checked against the v1.3 ranges, sent to the brain (--cmd)
AND worldsim (--world-ctl), logged as op cmd with "ends_run" in the old run, then a new run folder
`<time>-<scenario>` starts, runs/current moves, every viewer gets a fresh snapshot and the op cmd line again with
"starts_run". Visitors: one change per 120 s for everybody (cooldown shown on the page); operator/scripted: none.
The page shows the values in force from `brain map` (scenario, seed, specs), never what the visitor typed.

## HTTP API (the page uses these; paths also work under /verra/live/)
- `GET api/stream` SSE live: `snap` (full state) then `b` every 100 ms (only what changed; events in full).
- `GET api/replay?run=<id>&t=<s>&speed=<0.25..32>` SSE replay of a recorded run: `info`, `snap`, `b`..., `end`.
- `GET api/runs`, `GET api/status`, `GET api/frame?run=<id|current>&f=frames/<name>.f32`.

## Limits (defaults; flags in `hub.py --help`)
400 connections, 24 per IP; 200 live viewers, 8 streams per IP; 24 replays; per-client queue 64 batches (a slow client
is dropped); per-visitor / global buckets: order 1 per 5 s / 1 per s, kill 1 per 15 s / 1 per 4 s, person 1 per 10 s /
1 per 3 s, help click 1 per s; body 2 KB; person turned off by the hub 45 s after a visitor turned it on; Host allowlist
on every request, Origin allowlist on POST; files served only from site/ by name and from one run's frames/ by checked name.

## Page URL parameters
- `?view=2d|iso|3d` start in that view (default: 3D on desktop, 2D on phones)
- `?details=1` open with every panel (default: the simple view - floor, three steps, one headline number)
- `?replay=<run_id>&t=<s>` replay a recorded run
- `?nofallback=1` keep 3D even when the frame rate is low (recording on machines without a GPU)
- `?focus=cell0|outbound|exceptions|robot7` open framed there with the Director off (recording one arm)
- `?debug=geom` show, at every attach/release, the drawn cup tip vs the drawn tote it should be over (floor metres);
  any miss > 0.3 m is also reported to hub/logs/client_gpu.jsonl as a "GEOM" line
