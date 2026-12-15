import json, collections, sys
d = sys.argv[1]
A = [json.loads(l) for l in open(d + '/attempts.jsonl')]
L = [json.loads(l) for l in open(d + '/lines.jsonl')]
c = collections.Counter((a['tool'], a['layer'], a['held']) for a in A)
for k in sorted(c): print(k, c[k])
print(collections.Counter(a['method'] for a in A))
c = collections.Counter((l['layer'], l['tries'], l['tool'], l['nudged']) for l in L)
for k in sorted(c): print(k, c[k])
print('x', min(a['x'] for a in A), max(a['x'] for a in A), 'y', min(a['y'] for a in A), max(a['y'] for a in A),
      'z', min(a['z'] for a in A), max(a['z'] for a in A))
for z in sorted((a['z'], a['held'], a['open'], a['layer']) for a in A if a['tool'] == 'fingers'): print(z)
F = json.load(open(d + '/frames.json'))
print(collections.Counter((f['x0'], f['y0'], f['zfloor'], tuple(f['tote'])) for f in F))
