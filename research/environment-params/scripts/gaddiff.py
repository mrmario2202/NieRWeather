# Compare key look parameters between GAD XML files. Read-only.
# Usage: python -I gaddiff.py a.gad.xml b.gad.xml [...]
import sys, re
sys.stdout.reconfigure(encoding='utf-8')
def load(fn):
    t = open(fn, encoding='utf-8', errors='replace').read()
    out = {}
    f = re.search(r'<Filter>(.*?)</Filter>', t, re.S).group(1)
    for k in ('saido', 'color', 'bgColor', 'glareColor', 'addColor', 'referenceLuminance', 'eyeAddaptionSpeed'):
        m = re.search(r'<%s>([^<]*)</%s>' % (k, k), f); out['F.' + k] = m.group(1) if m else None
    m = re.search(r'<pnt>(.*?)</pnt>', f, re.S)
    out['F.pnt'] = ' '.join(re.findall(r'<value>([^<]*)</value>', m.group(1))) if m else None
    fp = re.search(r'<FogParam>(.*?)</FogParam>', t, re.S).group(1)
    for k in ('color', 'fogNear', 'fogFar', 'scrColor'):
        out['Fog0.' + k] = re.search(r'<%s>([^<]*)</%s>' % (k, k), fp).group(1)
    for p in ('m_DirAng', 'm_DirCol'):
        m = re.search(r'<prop name="%s">(.*?)</prop>' % p, t, re.S)
        out['L.' + p + '[0]'] = re.findall(r'<value>([^<]*)</value>', m.group(1))[0] if m else None
    for p in ('m_SkyLight', 'm_VleParam', 'm_VleColor', 'm_VleStepSize', 'm_ReferenceLuminance', 'm_EyeAddaptionSpeed', 'm_windParam', 'm_windVec', 'm_SAO_Param1', 'm_VignettoIntensity', 'm_diffusionParam', 'm_EnlDummyCubeColor'):
        m = re.search(r'<prop name="%s">([^<]*)</prop>' % re.escape(p), t)
        out['L.' + p] = m.group(1) if m else None
    return out
fs = sys.argv[1:]; ds = [load(f) for f in fs]
print('%-24s' % 'field' + ''.join('%-34s' % f.split('\')[-1].split('/')[-1][:30] for f in fs))
for k in ds[0]:
    vals = [d.get(k) or '-' for d in ds]
    mark = '*' if len(set(vals)) > 1 else ' '
    print(mark + '%-23s' % k + ''.join('%-34s' % v[:33] for v in vals))
