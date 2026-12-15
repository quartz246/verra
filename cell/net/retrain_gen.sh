#!/bin/bash
# retrain_gen.sh GEN "FAILDIR [FAILDIR...]" ["KIND,KIND,..."] - one generation of the grasp-net fix in the learning loop
# (qnx3, Dec 13). Fast simulation, development build, Linux.
#   1. base data: the current recipe (gen_data.py, 6000 frames, train kinds), generated once and cached in data_base/
#   2. failure data: gen_fail.py on the generation's failed-line frames (exact tote states, world labels)
#   3. train.py on base + failures -> grasp_net_weights_gGEN.h ; build/linux/vr_cell_gGEN
#   4. gate: the current cell vs vr_cell_gGEN on identical seeds (201-203 x 100 lines per kind; never the shift seeds),
#      every kind of the scenario (or the KIND list); writes gate_gGEN.json. KEEP only if first try on the failing kinds
#      rises by more than 2 points AND done does not fall AND no kind's first try falls by more than 5 points.
# Env: OFF (dev port offset, default 40), BASE_CELL (default build/linux/vr_cell), SCEN (default car_lean).
set -u
GEN=$1; FAILDIRS=$2; KINDS=${3:-}
N=$(cd "$(dirname "$0")" && pwd); C=$(cd $N/.. && pwd); V=$(cd $C/.. && pwd); cd $N
export VERRA_ROOT=$V        # run_dev.sh and the world come from this tree
SCEN=${SCEN:-car_lean}; OFF=${OFF:-40}; BASE_CELL=${BASE_CELL:-$C/build/linux/vr_cell}
G=g$(printf %02d $GEN); D=$N/data_$G; mkdir -p $D data_base
if [ ! -s data_base/part3.npz ]; then
  for s in 0 1 2 3; do python3 gen_data.py --out data_base/part$s.npz --frames 1500 --seed $s > data_base/gen$s.log 2>&1 & done; wait
fi
[ -s $D/fail.npz ] || python3 gen_fail.py --out $D/fail.npz $FAILDIRS | tee $D/gen_fail.log
[ -s $N/grasp_net_weights_$G.h ] || python3 train.py data_base/part*.npz $D/fail.npz --epochs 14 --out $N/grasp_net_weights_$G.h > $D/train.log 2>&1 || { echo "train failed"; exit 1; }
SRC="src/vr_cell.c src/arm.c src/grasp.c src/ipc.c src/net.c src/skill_ipc.c src/servo_out.c"
(cd $C && gcc -O2 -Wall -Wextra -std=gnu11 -I net -DGRN_WEIGHTS="\"grasp_net_weights_$G.h\"" -o build/linux/vr_cell_$G.tmp $SRC -lpthread -lm && mv -f build/linux/vr_cell_$G.tmp build/linux/vr_cell_$G) || exit 1
[ -n "$KINDS" ] || KINDS=$(python3 -c "import json;print(','.join(sorted(set(json.load(open('$V/world/scenarios/$SCEN.json'))['skus']))))")
for arm in base $G; do
  BIN=$BASE_CELL; [ $arm = base ] || BIN=$C/build/linux/vr_cell_$G
  for k in ${KINDS//,/ }; do for s in 201 202 203; do
    VR_CELL_BIN=$BIN VERRA_WATCH=0 VERRA_POLL_MS=2 OFF=$OFF bash $C/tools/run_dev.sh gate_${G}_${arm}_${k}_$s 100 3 "--grasp net --motion none --program $C/program.txt" "--seed $s --kinds $k --fast" > /dev/null
  done; done
done
python3 - "$G" "$KINDS" "$C/runs" "$D/gen_fail.log" <<'P'
import json, sys, math
G, kinds, runs = sys.argv[1], sys.argv[2].split(','), sys.argv[3]
def wil(k, n):
    p = k / n; z = 1.96; d = 1 + z*z/n; c = (p + z*z/(2*n)) / d; h = z*math.sqrt(p*(1-p)/n + z*z/(4*n*n)) / d; return [round(c-h, 4), round(c+h, 4)]
res = {}
for arm in ('base', G):
    for k in kinds:
        n = ok = ft = 0
        for s in (201, 202, 203):
            for l in open('%s/gate_%s_%s_%s_%d/telemetry.jsonl' % (runs, G, arm, k, s)):
                if '"k":"pick"' in l:
                    m = json.loads(l); n += 1; ok += bool(m['ok']); ft += bool(m['ok']) and m['tries'] == 1
        res.setdefault(k, {})[arm] = dict(lines=n, done=ok/n, first=ft/n, first_ci=wil(ft, n))
fail_kinds = [k for k in kinds if res[k]['base']['done'] < 0.95 or res[k]['base']['first'] < 0.6]
d_first = sum(res[k][G]['first'] - res[k]['base']['first'] for k in fail_kinds) / max(1, len(fail_kinds))
d_done = sum(res[k][G]['done'] - res[k]['base']['done'] for k in kinds) / len(kinds)
worst = min(res[k][G]['first'] - res[k]['base']['first'] for k in kinds)
keep = d_first > 0.02 and d_done >= -0.002 and worst > -0.05
out = dict(gen=G, keep=keep, failing_kinds=fail_kinds, mean_first_gain_failing=round(d_first, 4), mean_done_change=round(d_done, 4),
           worst_kind_first_change=round(worst, 4), per_kind=res, seeds=[201, 202, 203], lines_per_kind_per_arm=300,
           label='fast simulation, development build, Linux', data=open(sys.argv[4]).read().strip())
json.dump(out, open('gate_%s.json' % G, 'w'), indent=1)
print('%s: %s  failing-kind first try %+.1f pts, done %+.2f pts, worst kind %+.1f pts' % (G, 'KEEP' if keep else 'DROP', 100*d_first, 100*d_done, 100*worst))
P
