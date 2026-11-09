# Search decompressed CPK entries (glob-filtered) for byte needles. Read-only.
import sys, os, fnmatch, glob, re
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import cpk
sys.stdout.reconfigure(encoding='utf-8')
pats = sys.argv[2].split(','); needles = [n.encode() for n in sys.argv[3].split(',')]
for path in sorted(glob.glob(sys.argv[1])):
    f, h, rows = cpk.toc(path)
    for r in rows:
        if not any(fnmatch.fnmatch(r['_path'], p) for p in pats): continue
        if r['FileSize'] > 300_000_000: continue
        f.seek(r['_abs']); d = f.read(r['FileSize'])
        if d[:8] == b'CRILAYLA': d = cpk.crilayla(d, r['ExtractSize'])
        found = []
        for n in needles:
            for m in re.finditer(re.escape(n), d):
                s = d[max(0, m.start()-24):m.end()+24]
                found.append(re.sub(rb'[^\x20-\x7e]', b'.', s).decode())
                if len(found) > 3: break
        if found: print('%s:%s -> %s' % (os.path.basename(path), r['_path'], ' | '.join(found[:4])))
