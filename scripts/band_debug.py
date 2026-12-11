#!/usr/bin/env python3
"""band_debug.py: align oracle vs docsy word boxes on page 121, then simulate
the word-band join (TextRunService.Build as ported) over docsy's boxes and
print the bands that mix words from different visual lines."""
import sys

def load(path, has_id):
    words = []
    for line in open(path, encoding='utf-8'):
        if not line.startswith('W\t'): continue
        parts = line.rstrip('\n').split('\t')
        # W text x1 y1 x2 y2 [id]
        words.append((parts[1], [float(x) for x in parts[2:2 + (4 if len(parts) < 7 else 4)]]))
    return words

o = load('/tmp/o121_words.txt', False) if False else None
# oracle file is the page slice of the big dump: rebuild it here
o = []
for line in open('/tmp/o121.txt', encoding='utf-8'):
    if not line.startswith('W\t'): continue
    p = line.rstrip('\n').split('\t')
    o.append((p[1], [float(p[2]), float(p[3]), float(p[4]), float(p[5])]))
d = []
for line in open('/tmp/d121_words.txt', encoding='utf-8'):
    if not line.startswith('W\t'): continue
    p = line.rstrip('\n').split('\t')
    d.append((p[1], [float(p[2]), float(p[3]), float(p[4]), float(p[5])]))

print(f"oracle words={len(o)} docsy words={len(d)}")
if len(o) != len(d):
    print("COUNT MISMATCH - stopping")
    sys.exit(1)

# Box comparison. Oracle: x1 yb x2 yt (PDF y-up, page origin). Docsy: l b r t
# (cropbox-relative y-up). Compare x1,yb,x2,yt directly.
maxdx = maxdy = 0
worst = None
for i, ((ot, ob), (dt, db)) in enumerate(zip(o, d)):
    if ot != dt:
        print(f"text mismatch at {i}: oracle={ot!r} docsy={dt!r}")
        continue
    dx = max(abs(ob[0] - db[0]), abs(ob[2] - db[2]))
    dy = max(abs(ob[1] - db[1]), abs(ob[3] - db[3]))
    if dx > maxdx: maxdx, worst = dx, (i, ot, ob, db, 'x')
    if dy > maxdy: maxdy = dy
print(f"max |dx|={maxdx:.4f}  max |dy|={maxdy:.4f}")
if worst: print("worst:", worst)

# Simulate the band join over docsy's boxes (y-up here; the overlap math is
# orientation-free as long as bands and boxes share it).
# TextRunService.Build: words in content order; a word joins the FIRST line
# whose band overlaps its box by >= half the smaller height; the line's band
# grows as members join.
lines = []   # each: {'lo':..,'hi':..,'members':[i..]}
for i, (t, (l, b, r, tp)) in enumerate(d):
    h = tp - b
    joined = None
    for ln in lines:
        ov = min(ln['hi'], tp) - max(ln['lo'], b)
        if ov >= 0.5 * min(ln['hi'] - ln['lo'], h):
            joined = ln
            break
    if joined is None:
        lines.append({'lo': b, 'hi': tp, 'members': [i]})
    else:
        joined['members'].append(i)
        joined['lo'] = min(joined['lo'], b)
        joined['hi'] = max(joined['hi'], tp)

print(f"\nbands={len(lines)}")
# A band is WRONG if its members' own boxes span more than ~1.4 line pitch
pitch = 16.0
bad = 0
for k, ln in enumerate(lines):
    ys = [(d[i][1][1], d[i][1][3]) for i in ln['members']]
    lo = min(y[0] for y in ys); hi = max(y[1] for y in ys)
    if hi - lo > pitch * 1.5:
        bad += 1
        texts = [d[i][0] for i in ln['members'][:14]]
        print(f"  band {k}: span {lo:.1f}-{hi:.1f} n={len(ln['members'])}: {' '.join(texts)}")
print(f"mixed bands: {bad}")
