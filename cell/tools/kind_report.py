#!/usr/bin/env python3
# kind_report.py RUN OUT KIND - turn a run with VERRA_SAVE_FRAMES=1 into the agent's field-data folder (no truth)
import json, os, shutil, sys
run, out, kind = sys.argv[1:4]; program = sys.argv[4] if len(sys.argv) > 4 else 'builtin'
if os.path.exists(out): shutil.rmtree(out)
os.makedirs(out + '/frames')
G = dict(w=200, h=134, x0=0.7, y0=-0.301, res=0.003, zfloor=0.15, tote=[0.7, -0.301, 1.3, 0.101])
frames = {}; attempts = []; lines = []; last = {}
for l in open(run + '/telemetry.jsonl'):
    m = json.loads(l); s, k = m.get('src'), m.get('k')
    if s == 'cell' and k == 'vision':
        last[m['cell']] = m
        f = m.get('frame', '')
        if f and f not in frames:
            frames[f] = dict(file=f, line=m['task'], cell=m['cell'], **G)
            src = os.path.join(run, f)
            if os.path.exists(src): shutil.copy(src, os.path.join(out, f))
    elif s == 'world' and k in ('attach', 'miss'):
        v = last.get(m['cell'])
        if v: attempts.append(dict(line=v['task'], layer=v['layer'], tool=v['tool'], method=v['method'], x=v['x'], y=v['y'], z=v['z'],
                                   yaw=v['yaw'], open=v['open'], held=k == 'attach', frame=v.get('frame', '')))
    elif s == 'cell' and k == 'pick':
        lines.append(dict(line=m['task'], ok=m['ok'], layer=m['layer'], tries=m['tries'], tool=m['tool'], nudged=m['nudged'], exception=m['exception']))
json.dump(list(frames.values()), open(out + '/frames.json', 'w'), indent=0)
with open(out + '/attempts.jsonl', 'w') as f:
    for a in attempts: f.write(json.dumps(a) + '\n')
with open(out + '/lines.jsonl', 'w') as f:
    for a in lines: f.write(json.dumps(a) + '\n')
n = len(lines); ok = sum(x['ok'] for x in lines); held = sum(a['held'] for a in attempts)
summary = 'kind %s: %d lines, %d done (%.0f%%), %d exceptions, %.2f tries/line; %d attempts, %d held; %d frames' % (
    kind, n, ok, 100.0 * ok / max(n, 1), n - ok, sum(x['tries'] for x in lines) / max(n, 1), len(attempts), held, len(frames))
open(out + '/README.md', 'w').write(('''# Field data: %s (SIMULATED world, program in use: ''' + program + ''', vr_cell Linux build)
%s
- frames/*.f32: float32 little-endian heights in metres (z up), row-major, w x h, row j = y increasing,
  pixel (i,j) centre = (x0+(i+0.5)*res, y0+(j+0.5)*res) in the cell frame. NaN = no return.
- frames.json: geometry per frame and the line it was taken for. tote = [x0, y0, x1, y1] interior bounds.
- attempts.jsonl: every grasp attempt (layer 1-4, tool suction|fingers, point, yaw/open for fingers, held or not,
  the frame it was planned on). lines.jsonl: per line result.
- No truth: no item poses, no reasons for misses.
''') % (kind, summary))
print('program', program, '-', summary); print('field data in', out)
