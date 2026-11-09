# Scan DAT-like entries inside CPKs for GAD / GAArea / Sst / seq names (read-only).
import sys, os, fnmatch, glob
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import cpk, dat
sys.stdout.reconfigure(encoding='utf-8')
pats = sys.argv[2].split(',')
hits = {}
for path in sorted(glob.glob(sys.argv[1])):
    f, h, rows = cpk.toc(path)
    for r in rows:
        if not any(fnmatch.fnmatch(r['_path'], p) for p in pats): continue
        if r['FileSize'] > 200_000_000: continue
        f.seek(r['_abs']); d = f.read(r['FileSize'])
        if d[:8] == b'CRILAYLA': d = cpk.crilayla(d, r['ExtractSize'])
        if d[:4] != b'DAT\0': continue
        try: names = [n for n, o, s in dat.entries(d)]
        except Exception as e: continue
        sel = [n for n in names if n.endswith(('.gad', '.seq')) or 'GAArea' in n or 'Sst' in n or 'EffectArea' in n]
        if sel:
            print('%s:%s -> %s' % (os.path.basename(path), r['_path'], ' '.join(sel[:12]) + (' ...(%d)' % len(sel) if len(sel) > 12 else '')))
