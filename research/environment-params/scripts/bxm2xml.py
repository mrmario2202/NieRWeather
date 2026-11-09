# Read-only BXM (Platinum binary XML; also .gad/.sar/.seq) -> XML text.
# Usage: python -I bxm2xml.py <in.bxm|.gad> [out.xml]
import sys, struct
def parse(d):
    typ = d[:4]
    flags, ncount, dcount, dsize = struct.unpack('>IHHI', d[4:16])
    nodes = [struct.unpack('>HHHH', d[16+8*i:24+8*i]) for i in range(ncount)]
    doff = 16 + 8*ncount
    datas = [struct.unpack('>HH', d[doff+4*i:doff+4*i+4]) for i in range(dcount)]
    soff = doff + 4*dcount
    def s(o):
        if o == 0xFFFF: return None
        e = d.index(b'\0', soff+o)
        raw = d[soff+o:e]
        try: return raw.decode('utf-8')
        except UnicodeDecodeError: return raw.decode('shift_jis', 'replace')
    out = []
    for cc, fc, ac, di in nodes:
        name, val = s(datas[di][0]), s(datas[di][1])
        attrs = [(s(datas[di+1+k][0]), s(datas[di+1+k][1])) for k in range(ac)]
        out.append(dict(name=name, value=val, attrs=attrs, children=list(range(fc, fc+cc)) if cc else []))
    return typ, out
def esc(x):
    return x.replace('&','&amp;').replace('<','&lt;').replace('>','&gt;')
def dump(nodes, i=0, ind=0, w=None):
    n = nodes[i]; t = '  '*ind
    a = ''.join(' %s="%s"' % (k, esc(v or '')) for k, v in n['attrs'])
    if n['children']:
        w.append('%s<%s%s>%s' % (t, n['name'], a, esc(n['value'] or '')))
        for c in n['children']: dump(nodes, c, ind+1, w)
        w.append('%s</%s>' % (t, n['name']))
    elif n['value'] is not None:
        w.append('%s<%s%s>%s</%s>' % (t, n['name'], a, esc(n['value']), n['name']))
    else:
        w.append('%s<%s%s/>' % (t, n['name'], a))
if __name__ == '__main__':
    d = open(sys.argv[1], 'rb').read()
    typ, nodes = parse(d)
    w = ['<!-- %s -->' % typ.decode('ascii', 'replace')]
    dump(nodes, 0, 0, w)
    txt = '\n'.join(w) + '\n'
    if len(sys.argv) > 2: open(sys.argv[2], 'w', encoding='utf-8').write(txt)
    else:
        sys.stdout.reconfigure(encoding='utf-8'); sys.stdout.write(txt)
