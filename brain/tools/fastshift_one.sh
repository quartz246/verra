#!/bin/bash
# fastshift_one.sh <out_dir> <seed> <base_port> [gen.json]
# One fast-simulation shift (development build, NOT the QNX floor): the brain's fast build (virtual clock, robots
# stepped in-process, same decision code as the QNX brain) + 8 real vr_cell processes (--motion none) + one world,
# all on this machine. Output: <out_dir>/tel.jsonl (telemetry in shift time), brain.err, summary.json.
# gen.json (optional): {"scenario":"car_lean","hours":8,"robots":60,"cells":8,"rate":30,
#                       "brain_args":["--cell-cap","2"], "skills":{"lean_panel":"lean_panel_v3"}}
# Needs KIT (default: alongside this script: ../build/linux/vr_brain_fast, ../../fastkit/{cell,world}).
set -u
OUT=$1; SEED=$2; P=$3; GEN=${4:-}
HERE=$(cd "$(dirname "$0")" && pwd); B=${KIT_BASE:-$(cd "$HERE/.." && pwd)}   # brain folder (KIT_BASE when run from a generation's script copy)
KIT=${KIT:-$(cd "$B/../fastkit" 2>/dev/null && pwd)}
[ -n "$GEN" ] && GK=$(python3 -c "import json; print(json.load(open('$GEN')).get('kit',''))") && [ -n "$GK" ] && KIT=$(cd "$B/../$GK" && pwd)   # gen.json "kit": "fastkit_v22"
mkdir -p "$OUT/world"
OUT=$(cd "$OUT" && pwd)
val() { python3 -c "import json,sys; g=json.load(open('$GEN')) if '$GEN' else {}; v=g.get('$1','$2'); print(' '.join(v) if isinstance(v,list) else v)"; }
SCEN=$(val scenario car_lean); MAPN=$(val map ""); HOURS=$(val hours 8); ROBOTS=$(val robots 60); CELLS=$(val cells 8); RATE=$(val rate 30)
BARGS=$(val brain_args "")
WARGS=$(val world_args "")    # e.g. ["--fast","--keep-fail","--stock-totes","1000-1408"]
SKILLS=$( [ -n "$GEN" ] && python3 -c "import json; g=json.load(open('$GEN')); print(' '.join('%s=%s'%(k,v) for k,v in g.get('skills',{}).items()))" )
DUR=$(python3 -c "print(int(float('$HOURS')*3600))")
# schedule (shift seconds -> brain command): kills on the road (default one per shift hour, 20 s down, starting at 30 min)
# plus any "schedule": [[t, {cmd}], ...] from gen.json; "auto_retry": true (default) adds --auto-retry
python3 - "$GEN" "$DUR" > "$OUT/schedule.txt" <<'PY'
import json, sys
g = json.load(open(sys.argv[1])) if sys.argv[1] else {}
dur = float(sys.argv[2]); k = g.get('kills', {"every_s": 3600, "down_s": 20, "first_s": 1800})
ev = []
if k and k.get('every_s'):
    t = k.get('first_s', 1800)
    while t < dur:
        ev.append((t, {"cmd": "kill", "where": "road", "down_s": k.get('down_s', 20), "retry_s": 300})); t += k['every_s']
for t, c in g.get('schedule', []): ev.append((t, c))
for t, c in sorted(ev, key=lambda e: e[0]): print('%.1f %s' % (t, json.dumps(c, separators=(',', ':'))))
PY
CENV=$(python3 -c "import json; g=json.load(open('$GEN')) if '$GEN' else {}; print(' '.join('%s=%s'%(k,v) for k,v in g.get('cell_env',{}).items()))")   # e.g. {"VERRA_POLL_MS":"2"}
AUTO=$(python3 -c "import json; g=json.load(open('$GEN')) if '$GEN' else {}; print('--auto-retry' if g.get('auto_retry', True) else '')")
WPORT=$P; WCTL=$((P+1)); INTAKE=$((P+2)); CMD=$((P+3))
SOCK=${TMPDIR:-/tmp}/vr-fs-$P.sock; rm -f $SOCK
# skill sockets: a short folder (the cell keeps a skill socket path in 80 bytes; a longer path silently fails every skill call)
SKD=${TMPDIR:-/tmp}/vrsk-$P; rm -rf $SKD; mkdir -p $SKD; [ ${#SKD} -lt 50 ] || { echo "skill socket folder path too long: $SKD" >&2; exit 3; }
PIDS=()
cleanup() { for p in "${PIDS[@]}"; do kill $p 2>/dev/null; done; sleep 1; for p in "${PIDS[@]}"; do kill -9 $p 2>/dev/null; done; rm -f $SOCK; rm -rf $SKD
  # failed-pick frames never stay raw, even when the shift is stopped: pack them (lossless), then drop the raw folder
  if [ -d "$OUT/world/fail" ]; then sleep 0.5; tar cf - -C "$OUT/world" fail 2>/dev/null | zstd -3 -q -f -o "$OUT/world_fail.tar.zst" 2>/dev/null && zstd -t -q "$OUT/world_fail.tar.zst" && rm -rf "$OUT/world/fail"; fi; }
trap 'cleanup; exit 143' TERM INT
trap cleanup EXIT
# world: one per shift (tote contents follow the tote id across arms)
VERRA_WATCH=0 python3 "$KIT/world/worldsim.py" --port $WPORT --ctl 127.0.0.1:$WCTL --hub 127.0.0.1:$INTAKE --run "$OUT/world" \
    --scenario $SCEN --seed $SEED --finite-stock $WARGS > "$OUT/world.log" 2>&1 &
PIDS+=($!)
# skill runners named by the generation
SKARGS=""
for kv in $SKILLS; do
  k=${kv%%=*}; n=${kv#*=}; SKARGS="$SKARGS --skill $kv"
  SB="$KIT/cell/skills/$n"; [ -n "${SKILL_BIN:-}" ] && [ -x "$SKILL_BIN/$n" ] && SB="$SKILL_BIN/$n"   # a generation's own build first, then the kit's
  [ -x "$SB" ] && { VERRA_SKILL_DIR="$SKD" "$SB" --name $n > "$OUT/skill_$n.log" 2>&1 & PIDS+=($!); }
done
for i in $(seq 1 50); do (exec 3<>/dev/tcp/127.0.0.1/$WPORT) 2>/dev/null && break; sleep 0.1; done
# the brain (fast build): telemetry to a file in shift time; cells' and world's telemetry come in on the intake port
export VERRA_IPC_NAME=verra/fs-$P VERRA_BRAIN_SOCK=$SOCK VERRA_WORLD_CTL=127.0.0.1:$WCTL VERRA_WORLD_DIR="$KIT/world/scenarios"
S0=$(date +%s.%N)
cd "$OUT"   # the brain keeps its restart files (vr_brain_pockets.txt, _skills.txt, _backlog.txt) in its cwd: one folder per shift, never shared
"${BRAIN_BIN:-$B/build/linux/vr_brain_fast}" --motion 0 --map "$B/scenarios/${MAPN:-$SCEN}.map" --scenario $SCEN --kinds "$KIT/world/scenarios/$SCEN.json" \
    --robots $ROBOTS --cells $CELLS --seed $SEED --rate $RATE --duration $DUR --hub 127.0.0.1:9 --cmd-port $CMD \
    --tel-file "$OUT/tel.jsonl" --intake-port $INTAKE --summary "$OUT/brain_summary.json" --schedule "$OUT/schedule.txt" $AUTO $SKARGS $BARGS > "$OUT/brain.out" 2> "$OUT/brain.err" &
BP=$!; PIDS+=($BP)
for i in $(seq 1 50); do [ -S $SOCK ] && break; sleep 0.05; done
for c in $(seq 0 $((CELLS-1))); do
  VERRA_HUB=127.0.0.1:$INTAKE VERRA_WORLD=127.0.0.1:$WPORT VERRA_BRAIN_SOCK=$SOCK VERRA_IPC_NAME=verra/fs-$P VERRA_WATCH=0 \
  VERRA_SKILL_DIR="$SKD" VERRA_GRASP=net env $CENV \
    "$KIT/cell/vr_cell" --cell $c --grasp net --motion none --program "$KIT/cell/program.txt" > "$OUT/cell$c.log" 2>&1 &
  PIDS+=($!)
done
wait $BP
S1=$(date +%s.%N)
python3 - "$OUT" "$S0" "$S1" "$DUR" "$SEED" "$SCEN" <<'EOF'
import json, sys
out, s0, s1, dur, seed, scen = sys.argv[1], float(sys.argv[2]), float(sys.argv[3]), float(sys.argv[4]), int(sys.argv[5]), sys.argv[6]
meta = {"kind": "fast simulation, development build, not the QNX floor", "seed": seed, "scenario": scen,
        "shift_s": dur, "wall_s": round(s1 - s0, 1), "speed_x": round(dur / max(0.1, s1 - s0), 1)}
json.dump(meta, open(out + "/run.json", "w"), indent=1)
print(json.dumps(meta))
EOF
