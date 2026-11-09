"""Read-only: find E8/E9 rel32 call/jmp sites targeting given RVAs and decode nearby rip-relative float constants."""
import struct, sys, re
import numpy as np
sys.path.insert(0, ".")
from xref_scan import load
d, base, secs = load(sys.argv[1])
_, tva, tvsz, traw, trsz = [s for s in secs if s[0] == ".text"][0]
def rva2off(r):
    for n, va, vsz, raw, rsz in secs:
        if va <= r < va + rsz:
            return r - va + raw
    return None
buf = np.frombuffer(d, dtype=np.uint8, count=trsz, offset=traw).astype(np.int64)
n = trsz - 8
val = buf[1:n+1] | (buf[2:n+2] << 8) | (buf[3:n+3] << 16) | (buf[4:n+4] << 24)
val = np.where(val >= 2**31, val - 2**32, val)
pos = np.arange(n, dtype=np.int64)
for arg in sys.argv[2:]:
    t = int(arg, 16)
    hits = np.nonzero((pos + tva + 5 + val == t) & ((buf[0:n] == 0xE8) | (buf[0:n] == 0xE9)))[0]
    print("== callers of", hex(t), len(hits))
    for h in hits[:12]:
        ctx = bytes(buf[h-64:h+16].astype(np.uint8))
        print("  call @RVA 0x%x: %s" % (tva + h, ctx.hex()))
        # rip-relative float loads/mul/div within ctx
        for m in re.finditer(rb"\xf3\x0f([\x10\x59\x5e\x58\x5c])([\x05\x0d\x15\x1d\x25\x2d\x35\x3d])(....)", ctx, re.S):
            ins = tva + h - 64 + m.start()
            tgt = ins + 8 + struct.unpack("<i", m.group(3))[0]
            o = rva2off(tgt)
            f = struct.unpack_from("<f", d, o)[0] if o else None
            op = {0x10:"movss",0x59:"mulss",0x5e:"divss",0x58:"addss",0x5c:"subss"}[m.group(1)[0]]
            print("      %s xmm%d,[0x%x] = %r" % (op, (m.group(2)[0]>>3)&7, tgt, f))
