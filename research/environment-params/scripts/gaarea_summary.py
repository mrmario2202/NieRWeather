# Summarise GAArea.bxm.xml files: per room, FilterName -> FilterIds/FogIds/GradingIds/SkyIds/TransitionFrames. Read-only.
import sys, glob, os, re, collections
sys.stdout.reconfigure(encoding='utf-8')
for fn in sorted(glob.glob(os.path.join(sys.argv[1], '*_GAArea.bxm.xml'))):
    room = os.path.basename(fn).split('_')[0]
    t = open(fn, encoding='utf-8', errors='replace').read()
    agg = collections.OrderedDict()
    for ga in re.findall(r'<GraphicAdjustInfo>(.*?)</GraphicAdjustInfo>', t, re.S):
        g = dict(re.findall(r'<(\w+)>([^<]*)</\1>', ga))
        a = agg.setdefault(g.get('FilterName'), collections.defaultdict(set))
        for k in ('FilterId', 'FogId', 'GradingId', 'SkyId', 'TransitionFrame'):
            if k in g: a[k].add(g[k])
        a['n'].add(len(a['n']))
    print('== %s (%d volumes)' % (room, t.count('<GA>')))
    for name, a in agg.items():
        print('  %-20s n=%-3d Filter=%s Fog=%s Grading=%s Sky=%s Trans=%s' % (name, len(a['n']), ','.join(sorted(a['FilterId'])), ','.join(sorted(a['FogId'])), ','.join(sorted(a['GradingId'])), ','.join(sorted(a['SkyId'])), ','.join(sorted(a['TransitionFrame']))))
