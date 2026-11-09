# List RIP-relative code refs into [lo,hi) with containing function. Read-only.
# Usage: python -I xrefrange.py <exe> <lo_hex> <hi_hex>
import sys, os, numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pe import PE
pe = PE(sys.argv[1]); lo = int(sys.argv[2], 16); hi = int(sys.argv[3], 16)
n, va, vs, ra, rs = pe.sec('.text')
res = []
for k in range(4):
    cnt = (rs - k) // 4
    v = np.frombuffer(pe.d, dtype='<i4', count=cnt, offset=ra + k).astype(np.int64)
    pos = np.arange(cnt, dtype=np.int64) * 4 + k
    tgt = va + pos + 4 + v
    for h in np.nonzero((tgt >= lo) & (tgt < hi))[0]:
        res.append((int(tgt[h]), int(va + pos[h])))
res.sort()
for t, r in res:
    f = pe.func_of(r)
    print('%#x <- %#x  %s  func %s' % (t, r, pe.read(r - 4, 8).hex(' '), hex(f[0]) if f else None))
