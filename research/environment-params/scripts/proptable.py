# Decode Platinum property-reflection tables (name ptr, type, offset, count) from the exe. Read-only.
# Usage: python -I proptable.py <exe> <start_rva_hex> [stride_hex] [max]
import sys, os, struct
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pe import PE
pe = PE(sys.argv[1]); r = int(sys.argv[2], 16)
stride = int(sys.argv[3], 16) if len(sys.argv) > 3 else 0x38
mx = int(sys.argv[4]) if len(sys.argv) > 4 else 400
def cstr(va):
    rva = va - pe.base
    o = pe.rva2off(rva)
    if o is None: return None
    e = pe.d.index(b'\0', o)
    return pe.d[o:e].decode('latin1')
bad = 0
for k in range(mx):
    b = pe.read(r + k * stride, stride)
    p, = struct.unpack_from('<Q', b, 0)
    if not (pe.base < p < pe.base + 0x2000000):
        bad += 1
        if bad > 2: break
        continue
    bad = 0
    s = cstr(p)
    w = struct.unpack_from('<' + 'I' * (stride // 4), b)
    print('%#x  %-32s type=%-3d off=%#06x cnt=%-3d rest=%s' % (r + k * stride, s, w[2], w[4], w[6], ' '.join('%x' % x for x in w[7:])))
