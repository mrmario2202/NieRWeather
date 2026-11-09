# Summarise GAD schema: element paths (prop name attrs folded in), counts, sample values.
import sys, glob, os, collections
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bxm2xml import parse
sys.stdout.reconfigure(encoding='utf-8')
paths = collections.OrderedDict()
files = sorted(glob.glob(sys.argv[1]))
for fn in files:
    typ, nodes = parse(open(fn, 'rb').read())
    seen = set()
    def walk(i, p):
        n = nodes[i]
        nm = n['name']
        for k, v in n['attrs']:
            if k == 'name': nm = '%s[%s]' % (nm, v)
        if nm == 'value': nm = 'value[]'
        q = p + '/' + nm
        if q not in seen:
            seen.add(q)
            e = paths.setdefault(q, [0, collections.Counter()])
            e[0] += 1
        if n['value'] is not None and not n['children']:
            paths[q][1][n['value']] += 1
        for c in n['children']: walk(c, q)
    walk(0, '')
for q, (cnt, vals) in paths.items():
    top = ', '.join('%s(x%d)' % (v, c) for v, c in vals.most_common(4))
    print('%-75s files=%-4d distinct=%-5d %s' % (q, cnt, len(vals), top[:150]))
