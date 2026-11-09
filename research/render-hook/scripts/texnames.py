import sys, os, struct
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from collections import Counter, defaultdict
import importlib.util
spec = importlib.util.spec_from_file_location('rdef_mod', os.path.join(os.path.dirname(os.path.abspath(__file__)), 'rdef.py'))
src = open(spec.origin).read().replace('\nmain()\n', '\n')
ns = {}; exec(compile(src, 'rdef.py', 'exec'), ns)
d = sys.argv[1]
rows = [l.rstrip('\n').split('\t') for l in open(os.path.join(d, 'shader_hashes.tsv'))][1:]
cache = {}; names = Counter(); users = defaultdict(list)
for cont, off, size, typ, model, h in rows:
    if cont not in cache: cache[cont] = open(os.path.join(d, cont), 'rb').read()
    info = ns['parse_rdef'](cache[cont][int(off):int(off)+int(size)])
    for b in info['binds']:
        if b[1] == 2:
            key = (b[0], b[2]); names[key] += 1; users[key].append((cont, typ, h))
for (n, slot), c in sorted(names.items(), key=lambda kv: -kv[1]):
    if any(s in n.lower() for s in sys.argv[2:]) or not sys.argv[2:]:
        print('%-40s t%-3d x%d  e.g. %s' % (n, slot, c, users[(n, slot)][:3]))
