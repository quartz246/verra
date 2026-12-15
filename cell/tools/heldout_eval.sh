#!/bin/bash
# heldout_eval.sh KIND PROGRAM OUTDIR [SEEDS] [LINES_PER_SEED] - run one program (a deployed skill name, or "builtin")
# on a fixed held-out set (default seeds 101,102,103 x 200 lines = 600 lines), SIMULATED world, vr_cell Linux build,
# motion none, fully automated. Writes OUTDIR/heldout.json and heldout.txt.
set -u
KIND=$1; PROG=$2; OUT=$3; SEEDS=${4:-101,102,103}; N=${5:-200}
V=${VERRA_ROOT:-$(cd "$(dirname "$0")/../.." && pwd)}; C=$V/cell; mkdir -p "$OUT"
export OFF=${OFF:-20}
RUNS=""
for S in ${SEEDS//,/ }; do
  TAG=heldout_${KIND}_${PROG}_$S
  if [ "$PROG" = builtin ]; then
    bash $C/tools/run_dev.sh $TAG $N 3 "--grasp net --motion none" "--seed $S --kinds $KIND" > /dev/null
  else
    MAP=$(python3 -c "print(','.join(f'{s}:$PROG' for s in range(24)))")
    SKILL_BIN=$C/build/linux/skills/$PROG SKILL_NAME=$PROG SKILL_MAP=$MAP \
      bash $C/tools/run_dev.sh $TAG $N 3 "--grasp net --motion none" "--seed $S --kinds $KIND" > /dev/null
  fi
  RUNS="$RUNS $C/runs/$TAG"
done
python3 - "$KIND" "$PROG" "$OUT" "$SEEDS" $RUNS <<'P'
import json, math, sys
kind, prog, out, seeds, runs = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4], sys.argv[5:]
n = ok = first = tries = by_skill = 0
for r in runs:
    for l in open(r + '/telemetry.jsonl'):
        m = json.loads(l)
        if m.get('src') == 'cell' and m.get('k') == 'pick':
            n += 1; ok += bool(m['ok']); tries += m['tries']; first += bool(m['ok']) and m['tries'] == 1
            by_skill += m.get('skill', 'builtin') != 'builtin'
def wil(k, n):
    p = k / n; z = 1.96; d = 1 + z*z/n; c = (p + z*z/(2*n)) / d; h = z*math.sqrt(p*(1-p)/n + z*z/(4*n*n)) / d
    return c - h, c + h
lo, hi = wil(ok, n)
res = dict(kind=kind, program=prog, seeds=seeds, lines=n, done=round(ok/n, 4), done_lo=round(lo, 4), done_hi=round(hi, 4),
           first_try=round(first/n, 4), tries_per_line=round(tries/n, 3), exceptions=n-ok, lines_planned_by_skill=by_skill,
           platform='Linux build of vr_cell, simulated world, motion none, fully automated')
json.dump(res, open(out + '/heldout.json', 'w'), indent=1)
txt = '%s %s held-out %s: %d lines, done %.1f%% [%.1f, %.1f], first try %.1f%%, %.2f tries/line, %d exceptions (skill planned %d lines)' % (
      kind, prog, seeds, n, 100*res['done'], 100*lo, 100*hi, 100*res['first_try'], res['tries_per_line'], res['exceptions'], by_skill)
open(out + '/heldout.txt', 'w').write(txt + '\n'); print(txt)
P
