"""Classify game shaders by reflection: which use SceneBuffer, UI cbuffers, g_ZTexture etc.
Usage: python -I classify.py <extracted/shaders>"""
import sys, os
from collections import defaultdict, Counter
src = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'rdef.py')).read().replace('\nmain()\n', '\n')
ns = {}; exec(compile(src, 'rdef.py', 'exec'), ns)
d = sys.argv[1]
rows = [l.rstrip('\n').split('\t') for l in open(os.path.join(d, 'shader_hashes.tsv'))][1:]
cache = {}; out = []
for cont, off, size, typ, model, h in rows:
    if cont not in cache: cache[cont] = open(os.path.join(d, cont), 'rb').read()
    info = ns['parse_rdef'](cache[cont][int(off):int(off)+int(size)])
    cbs = sorted(set('%s@b%d' % (b[0], b[2]) for b in info['binds'] if b[1] == 0))
    texs = sorted(set('%s@t%d' % (b[0], b[2]) for b in info['binds'] if b[1] in (2, 5, 7)))
    out.append((cont, typ, h, cbs, texs))
ui = [r for r in out if any('UI' in c for c in r[3])]
print('UI-cbuffer shaders:', len(ui))
for r in ui: print('  ', r[0], r[1], r[2], r[3], r[4])
print()
print('shader2.dat PS list:')
for r in out:
    if r[0] == 'shader2.dat' and r[1] == 'ps': print('  ', r[2], r[3], r[4])
print()
c = Counter((r[0], r[1]) for r in out if any(x.startswith('SceneBuffer@b0') for x in r[3]))
print('SceneBuffer@b0 users', c)
z = Counter((r[0], r[1]) for r in out if any(x.startswith('g_ZTexture@t13') for x in r[4]))
print('g_ZTexture@t13 users', z)
lf = [r for r in out if any(x.startswith('LightFogParamBuffer') for x in r[3])]
print('LightFogParamBuffer users', len(lf), [r[2] for r in lf[:8]])
