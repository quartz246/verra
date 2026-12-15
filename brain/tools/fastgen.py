#!/usr/bin/env python3
"""fastgen.py DIR [--hosts FILE] [--no-setup] - run the generation of fast shifts that DIR/gen.json describes on
whatever machines the hosts file allows, block until done, then write DIR/shifts.csv, summary.json, failures.json.
Exit 0 only if every seed has a finished shift. Fast simulation, development build, NOT the QNX floor.

DIR/gen.json: everything fastshift_one.sh reads, plus
  "seeds": "1-20"                      which seeds (the same seed = the same orders, totes and kills in every generation)
  "skill_src": {"lean_panel_x1": "/abs/path/lean_panel_x1.c"}   pick programs to build for Linux on each host
  "skills": {"lean_panel": "lean_panel_x1"}                     which program each kind uses (built-ins come from the kit)
Hosts file (default: fast/hosts.txt next to the brain folder), one host per line: "<host> <shifts at a time>";
"workstation" or "local" = this machine (shifts under systemd-run, MemoryMax 3G, nice 10). "#" starts a comment.
A seed whose DIR/shifts/<seed>/summary.json exists is not run again (rerun = delete that folder). A failed shift is
retried once, on another host if there is one.
"""
import json, os, sys, subprocess, threading, queue, time, shutil, hashlib

HERE = os.path.dirname(os.path.abspath(__file__)); B = os.path.dirname(HERE); ROOT = os.path.dirname(B)
args = sys.argv[1:]
if not args or args[0].startswith('-'): print(__doc__); sys.exit(2)
G = os.path.abspath(args[0]); NAME = os.path.basename(G)
HOSTS = args[args.index('--hosts') + 1] if '--hosts' in args else os.path.join(ROOT, 'fast', 'hosts.txt')
SETUP = '--no-setup' not in args
gen = json.load(open(os.path.join(G, 'gen.json')))
a, _, z = str(gen.get('seeds', '1-20')).partition('-'); seeds = list(range(int(a), int(z or a) + 1))
kit = gen.get('kit', 'fastkit')
hosts = []
for ln in open(HOSTS):
    ln = ln.split('#')[0].split()
    if len(ln) >= 2 and int(ln[1]) > 0: hosts.append(('local' if ln[0] in ('local', 'workstation') else ln[0], int(ln[1])))
if not hosts: print('no hosts in', HOSTS); sys.exit(2)
os.makedirs(os.path.join(G, 'shifts'), exist_ok=True); os.makedirs(os.path.join(G, 'tools'), exist_ok=True)
log_f = open(os.path.join(G, 'fastgen.log'), 'a')
def log(*m):
    s = time.strftime('%H:%M:%S ') + ' '.join(str(x) for x in m); print(s, flush=True); log_f.write(s + '\n'); log_f.flush()
def sh(cmd, **kw): return subprocess.run(cmd, shell=True, capture_output=True, text=True, **kw)

# this generation's own copy of the scripts, the brain build and the pick programs' sources (never edited under a run)
HARNESS = 'fastgen-2026-12-14a (brain cwd per shift)'
for f in ('fastshift_one.sh', 'fast_summary.py'): shutil.copy(os.path.join(HERE, f), os.path.join(G, 'tools', f))
if gen.get('brain_bin'):          # a pinned brain binary: generations compared with each other use the very same file
    shutil.copy(gen['brain_bin'], os.path.join(G, 'tools', 'vr_brain_fast'))
else:
    subprocess.run(['make', '-C', B, 'build/linux/vr_brain_fast'], check=True, capture_output=True)
    shutil.copy(os.path.join(B, 'build/linux/vr_brain_fast'), os.path.join(G, 'tools'))
BRAIN_MD5 = hashlib.md5(open(os.path.join(G, 'tools', 'vr_brain_fast'), 'rb').read()).hexdigest()
json.dump({'brain_md5': BRAIN_MD5, 'harness': HARNESS, 'fastshift_one_md5': hashlib.md5(open(os.path.join(G, 'tools', 'fastshift_one.sh'), 'rb').read()).hexdigest()},
          open(os.path.join(G, 'tools', 'build.json'), 'w'), indent=1)
skdir = os.path.join(G, 'tools', 'skill_src'); os.makedirs(skdir, exist_ok=True)
for nm, src in gen.get('skill_src', {}).items(): shutil.copy(src, os.path.join(skdir, nm + '.c'))
SKILLKIT = os.path.join(ROOT, 'skillkit')   # qnx3's cell sources (src/vr_skill.c ...) and common/ headers, for "make skill"
def build_skills_local(out):
    os.makedirs(out, exist_ok=True)
    for nm in gen.get('skill_src', {}):
        r = sh('cd %s/cell && gcc -O2 -Wall -Wextra -Werror -std=gnu11 -I../common -Iskills -o %s/%s src/vr_skill.c src/skill_ipc.c src/ipc.c src/vs_lib.c %s/%s.c -lm'
               % (SKILLKIT, out, nm, skdir, nm))
        if r.returncode: log('skill', nm, 'does not build:', r.stderr[-800:]); sys.exit(3)

# hosts: copy brain + kit + skill kit, build (incremental), stage this generation's tools
def setup(h):
    if h == 'local': build_skills_local(os.path.join(G, 'tools', 'skills_bin')); return True
    t = '~/fastshift/runs/%s.tools' % NAME
    steps = ['ssh %s "mkdir -p ~/fastshift/brain ~/fastshift/runs ~/fastshift/tmp %s/skill_src %s/skills_bin"' % (h, t, t)]
    if SETUP:
        steps += ['rsync -a --delete %s/src %s/tools %s/scenarios %s/Makefile %s:fastshift/brain/' % (B, B, B, B, h),
                  'rsync -a %s/common/ %s:fastshift/common/' % (ROOT, h), 'rsync -a %s/%s %s:fastshift/' % (ROOT, kit, h),
                  'rsync -a %s %s:fastshift/' % (SKILLKIT, h),
                  'ssh %s "cd ~/fastshift/brain && TMPDIR=~/fastshift/tmp make build/linux/vr_brain_fast >/dev/null 2>&1; ls build/linux/vr_brain_fast"' % h]
    steps += ['rsync -a %s/gen.json %s:fastshift/runs/%s.gen.json' % (G, h, NAME),
              'rsync -a %s/tools/fastshift_one.sh %s/tools/fast_summary.py %s/tools/skill_src %s:fastshift/runs/%s.tools/' % (G, G, G, h, NAME),
              'rsync -a %s/tools/vr_brain_fast %s:fastshift/runs/%s.tools/vr_brain_fast' % (G, h, NAME)]   # the generation's own binary (same md5 on every host)
    for nm in gen.get('skill_src', {}):
        steps.append('ssh %s "cd ~/fastshift/skillkit/cell && TMPDIR=~/fastshift/tmp gcc -O2 -Wall -Wextra -Werror -std=gnu11 -I../common -Iskills -o %s/skills_bin/%s '
                     'src/vr_skill.c src/skill_ipc.c src/ipc.c src/vs_lib.c %s/skill_src/%s.c -lm"' % (h, t, nm, t, nm))
    for s in steps:
        r = sh(s)
        if r.returncode: log('setup failed on', h, ':', s[:120], r.stderr[-400:]); return False
    return True

ok_hosts = []
th = []; res = {}
def _s(h): res[h] = setup(h)
for h, n in hosts: t = threading.Thread(target=_s, args=(h,)); t.start(); th.append(t)
for t in th: t.join()
for h, n in hosts:
    if res.get(h): ok_hosts.append((h, n)); log(h, 'ready,', n, 'at a time')
if not ok_hosts: log('no host ready'); sys.exit(4)

for sd in sorted(os.listdir(os.path.join(G, 'shifts'))):   # leftovers of a stopped run: pack raw frames before anything else
    w = os.path.join(G, 'shifts', sd, 'world')
    if os.path.isdir(os.path.join(w, 'fail')):
        r = sh('tar cf - -C %s fail | zstd -3 -q -f -o %s/world_fail.tar.zst && zstd -t -q %s/world_fail.tar.zst && rm -rf %s/fail' % (w, os.path.dirname(w), os.path.dirname(w), w))
        log('packed leftover frames of seed', sd, 'ok' if r.returncode == 0 else 'FAILED')
SHIFT_S = float(gen.get('hours', 8)) * 3600
def done(s):     # finished = a summary whose telemetry reaches the end of the shift (a brain that died early does not count)
    try:
        d = json.load(open(os.path.join(G, 'shifts', str(s), 'summary.json')))
        return d.get('span_s', 0) >= SHIFT_S - 60 and not d.get('errors', {}).get('shift clock went backwards at a restart')
    except Exception: return False
q = queue.Queue(); tries = {}
for s in seeds:
    if not done(s): q.put(s)
log('%d seeds, %d to run, hosts %s' % (len(seeds), q.qsize(), ' '.join('%s:%d' % x for x in ok_hosts)))
base = int(gen.get('port_base', 0)) or 20000 + int(hashlib.md5(NAME.encode()).hexdigest(), 16) % 200 * 50   # ports: base + slot*10 (P..P+3); gen.json "port_base" overrides
# failed-pick camera frames (world/fail, true item poses beside them): packed, about 4.5x smaller
PACK = ("[ -d %s/world/fail ] && { if command -v zstd >/dev/null; then tar cf - -C %s/world fail | zstd -3 -q -o %s/world_fail.tar.zst; "
        "else tar czf %s/world_fail.tgz -C %s/world fail; fi; } && rm -rf %s/world/fail")
MIN_FREE_GB = 10
def free_gb(path): st = os.statvfs(path); return st.f_bavail * st.f_frsize / 1e9
def run_one(h, slot, s):
    p = base + slot * 10; o = os.path.join(G, 'shifts', str(s))
    if free_gb(G) < MIN_FREE_GB:      # the disk this generation writes to must keep 10 GB free
        log('NOT STARTING seed', s, 'on', h, ': only %.1f GB free on the disk of %s (need %d)' % (free_gb(G), G, MIN_FREE_GB)); time.sleep(60); return False
    if h == 'local':
        shutil.rmtree(o, ignore_errors=True)
        sh('systemd-run --user --quiet --wait -p MemoryMax=3G -p Nice=10 --unit=fastgen-%s-%d -E TMPDIR=/tmp -E KIT_BASE=%s -E BRAIN_BIN=%s/tools/vr_brain_fast '
           '-E SKILL_BIN=%s/tools/skills_bin bash %s/tools/fastshift_one.sh %s %d %d %s/gen.json' % (NAME, s, B, G, G, G, o, s, p, G))
        sh('python3 %s/tools/fast_summary.py %s/tel.jsonl --json %s/summary.json; gzip -f %s/tel.jsonl %s/brain.err; rm -f %s/cell*.log; %s' % (G, o, o, o, o, o, PACK % ((o,) * 6)))
    else:
        t = 'runs/%s.tools' % NAME; ro = 'runs/%s/%d' % (NAME, s)
        sh('ssh %s "cd ~/fastshift && export TMPDIR=~/fastshift/tmp && rm -rf %s && mkdir -p %s && KIT_BASE=~/fastshift/brain BRAIN_BIN=~/fastshift/%s/vr_brain_fast '
           'SKILL_BIN=~/fastshift/%s/skills_bin nice bash %s/fastshift_one.sh %s %d %d runs/%s.gen.json >/dev/null 2>&1; '
           'python3 %s/fast_summary.py %s/tel.jsonl --json %s/summary.json >/dev/null 2>&1; gzip -f %s/tel.jsonl %s/brain.err; rm -f %s/cell*.log; %s"'
           % (h, ro, ro, t, t, t, ro, s, p, NAME, t, ro, ro, ro, ro, ro, PACK % ((ro,) * 6)))
        os.makedirs(o, exist_ok=True); sh('rsync -a %s:fastshift/%s/ %s/' % (h, ro, o))
    return done(s)
def worker(h, slot):
    while True:
        try: s = q.get_nowait()
        except queue.Empty: return
        t0 = time.time(); ok = run_one(h, slot, s)
        if ok: log('seed', s, 'done on', h, '%.0f s' % (time.time() - t0))
        else:
            tries[s] = tries.get(s, 0) + 1; log('seed', s, 'FAILED on', h, '(try %d)' % tries[s])
            if tries[s] < 2: q.put(s)
th = []; slot = 0
for h, n in ok_hosts:
    for i in range(n): t = threading.Thread(target=worker, args=(h, slot)); t.start(); th.append(t); slot += 1
for t in th: t.join()
missing = [s for s in seeds if not done(s)]
if missing: log('MISSING seeds:', missing); sys.exit(1)
# every seed checked BEFORE summary.json / failures.json exist (a learner starts when they appear)
def check(s):
    d = json.load(open(os.path.join(G, 'shifts', str(s), 'summary.json'))); bad = []
    if d.get('span_s', 0) < SHIFT_S - 60: bad.append('shift ends at %s s, not %d' % (d.get('span_s'), SHIFT_S))
    if d.get('errors', {}).get('shift clock went backwards at a restart'): bad.append('shift clock went backwards')
    if d.get('errors', {}).get('carried orders changed across a restart'): bad.append('carried orders changed across a restart (restart files shared?)')
    lph = d.get('lines_per_hour', []); full = [x for x in lph[:int(SHIFT_S // 3600)]]
    if full:
        med = sorted(full)[len(full) // 2]
        odd = [(h + 1, x) for h, x in enumerate(full) if med <= 0 or x < 0.6 * med or x > 1.5 * med]
        if odd: bad.append('lines per hour outside 0.6-1.5x the median %s: %s' % (med, odd))
    if d.get('longest_idle_s', 0) >= 300: bad.append('floor idle %s s' % d.get('longest_idle_s'))
    if d.get('restart_min_sep_m') is not None and d['restart_min_sep_m'] < 0.5: bad.append('two robots within 0.5 m at a restart: %s' % d.get('restart_close'))
    if d.get('contacts'): log('NOTE seed %s: %s contacts %s' % (s, d['contacts'], d.get('examples', {}).get('contact')))
    finite = '--stock' not in gen.get('brain_args', []) or gen['brain_args'][gen['brain_args'].index('--stock') + 1] != '0'
    if finite and SHIFT_S >= 2 * 3600 and not d.get('resets', {}).get('restock'): bad.append('no restock in a finite-stock shift')
    return bad
problems = {s: check(s) for s in seeds}; problems = {s: b for s, b in problems.items() if b}
json.dump({'checked': len(seeds), 'failed': problems}, open(os.path.join(G, 'validation.json'), 'w'), indent=1)
if problems:
    for s, b in sorted(problems.items()): log('CORRUPT seed', s, ':', '; '.join(b))
    log('GENERATION FAILED: %d of %d seeds corrupt; no summary.json / failures.json written' % (len(problems), len(seeds))); sys.exit(5)
log('all %d seeds checked: clock forward, reach %d s, lines/hour in band, no idle stretch, restocks' % (len(seeds), SHIFT_S))
r = sh('python3 %s/fastgen_report.py %s' % (HERE, G)); log(r.stdout.strip() or r.stderr[-500:])
log('all %d shifts done' % len(seeds))
