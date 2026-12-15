#!/bin/bash
# fastshift.sh --gen DIR [--seeds 1-100] [--hosts host1,host2,local] [--per-host 2] [--no-setup]   (local = this machine)
# Runs one generation of fast simulated shifts (development build, NOT the QNX floor) across Linux hosts and
# collects them into DIR: DIR/gen.json is the generation's config (see fastshift_one.sh), results go to
# DIR/shifts/<seed>/{summary.json,run.json,tel.jsonl.gz,brain.err.gz}, then DIR/shifts.csv, DIR/summary.json and
# DIR/failures.json (tools/fastgen_report.py). The same seeds across generations compare shift for shift.
set -u
GEN=""; SEEDS="1-10"; HOSTS="local"; PER=2; SETUP=1
while [ $# -gt 0 ]; do case $1 in
  --gen) GEN=$2; shift 2;; --seeds) SEEDS=$2; shift 2;; --hosts) HOSTS=$2; shift 2;; --per-host) PER=$2; shift 2;;
  --no-setup) SETUP=0; shift;; *) echo "unknown $1"; exit 2;; esac; done
[ -n "$GEN" ] && [ -f "$GEN/gen.json" ] || { echo "need --gen DIR with DIR/gen.json"; exit 2; }
GEN=$(cd "$GEN" && pwd); NAME=$(basename "$GEN")
HERE=$(cd "$(dirname "$0")" && pwd); B=$(cd "$HERE/.." && pwd); KIT=${KIT:-$(cd "$B/../fastkit" && pwd)}
COMMON=${COMMON:-$(cd "$B/../common" && pwd)}
A=${SEEDS%-*}; Z=${SEEDS#*-}; IFS=, read -ra H <<< "$HOSTS"
mkdir -p "$GEN/shifts" "$GEN/tools"
cp "$B/tools/fastshift_one.sh" "$B/tools/fast_summary.py" "$GEN/tools/"     # this generation's own copy of the scripts
make -C "$B" build/linux/vr_brain_fast > /dev/null && cp "$B/build/linux/vr_brain_fast" "$GEN/tools/"   # and of the brain build (local runs)
if [ $SETUP = 1 ]; then
  for h in "${H[@]}"; do
    [ $h = local ] && { make -C "$B" build/linux/vr_brain_fast > /dev/null || exit 1; continue; }
    ssh $h "mkdir -p ~/fastshift/brain ~/fastshift/common ~/fastshift/fastkit ~/fastshift/runs" &&
    rsync -a --delete "$B/src" "$B/tools" "$B/scenarios" "$B/Makefile" $h:fastshift/brain/ &&
    rsync -a "$COMMON/" $h:fastshift/common/ && for kd in "$B"/../fastkit*; do rsync -a "$kd" $h:fastshift/ || exit 1; done &&
    ssh $h "mkdir -p ~/fastshift/tmp && cd ~/fastshift/brain && TMPDIR=~/fastshift/tmp make build/linux/vr_brain_fast 2>&1 | grep -E ' error' ; ls build/linux/vr_brain_fast >/dev/null" || { echo "setup failed on $h"; exit 1; }
    echo "$(date +%T) $h ready"
  done
fi
# assign seeds round robin; each host runs PER shifts at a time
for i in "${!H[@]}"; do
  h=${H[$i]}; list=""
  for s in $(seq $A $Z); do [ $(( (s - A) % ${#H[@]} )) = $i ] && list="$list $s"; done
  if [ $h = local ]; then     # this machine: shifts under systemd-run (MemoryMax, nice), output straight into DIR/shifts
    echo $list | tr ' ' '\n' | grep . | xargs -P $PER -I{} bash -c "p=\$(( 12000 + ({} % 50) * 10 )); o=$GEN/shifts/{}; \
       systemd-run --user --quiet --wait -p MemoryMax=3G -p Nice=10 --unit=fastshift-$NAME-{} -E KIT_BASE=$B -E BRAIN_BIN=$GEN/tools/vr_brain_fast bash $GEN/tools/fastshift_one.sh \$o {} \$p $GEN/gen.json > /dev/null 2>&1; \
       python3 $GEN/tools/fast_summary.py \$o/tel.jsonl --json \$o/summary.json > /dev/null 2>&1; gzip -f \$o/tel.jsonl \$o/brain.err; rm -f \$o/cell*.log; echo {} done" > "$GEN/host_local.log" 2>&1 &
    continue
  fi
  ssh $h "mkdir -p ~/fastshift/runs/$NAME.tools" && scp -q "$GEN/gen.json" $h:fastshift/runs/$NAME.gen.json && scp -q "$GEN/tools/fastshift_one.sh" "$GEN/tools/fast_summary.py" $h:fastshift/runs/$NAME.tools/ && ssh $h "cp ~/fastshift/brain/build/linux/vr_brain_fast ~/fastshift/runs/$NAME.tools/"
  ssh $h "cd ~/fastshift && export TMPDIR=~/fastshift/tmp && mkdir -p runs/$NAME tmp && echo $list | tr ' ' '\n' | grep . | \
     xargs -P $PER -I{} bash -c 'slot=\$(( {} % $PER )); p=\$(( 11000 + ({} % 50) * 10 )); o=runs/$NAME/{}; \
        KIT_BASE=~/fastshift/brain BRAIN_BIN=~/fastshift/runs/$NAME.tools/vr_brain_fast bash runs/$NAME.tools/fastshift_one.sh \$o {} \$p runs/$NAME.gen.json > /dev/null 2>&1; \
        python3 runs/$NAME.tools/fast_summary.py \$o/tel.jsonl --json \$o/summary.json > /dev/null 2>&1; \
        gzip -f \$o/tel.jsonl \$o/brain.err; rm -f \$o/cell*.log; echo {} done'" > "$GEN/host_$h.log" 2>&1 &
done
wait
for h in "${H[@]}"; do [ $h = local ] || rsync -a $h:fastshift/runs/$NAME/ "$GEN/shifts/"; done
python3 "$HERE/fastgen_report.py" "$GEN"
