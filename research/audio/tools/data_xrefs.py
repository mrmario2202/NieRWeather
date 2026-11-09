"""Read-only: list every RIP-relative reference in .text to the given data RVAs (hex), with raw bytes."""
import struct, sys
import numpy as np
sys.path.insert(0, ".")
from xref_scan import load
d, base, secs = load(sys.argv[1])
_, tva, tvsz, traw, trsz = [s for s in secs if s[0] == ".text"][0]
buf = np.frombuffer(d, dtype=np.uint8, count=trsz, offset=traw).astype(np.int64)
n = trsz - 8
val = buf[0:n] | (buf[1:n+1] << 8) | (buf[2:n+2] << 16) | (buf[3:n+3] << 24)
val = np.where(val >= 2**31, val - 2**32, val)
pos = np.arange(n, dtype=np.int64)
for arg in sys.argv[2:]:
    t = int(arg, 16)
    print("== target RVA", hex(t))
    # instruction end may be disp+4 (+0, +1 imm8, +4 imm32)
    for extra in (0, 1, 4):
        hits = np.nonzero(pos + tva + 4 + extra + val == t)[0]
        for h in hits:
            modrm = buf[h-1]
            if (modrm & 0xC7) != 0x05:
                continue
            s = bytes(buf[h-4:h+4+extra].astype(np.uint8)).hex()
            ctx = bytes(buf[h-24:h+24].astype(np.uint8)).hex()
            print("  ref @RVA 0x%x extra=%d  ins~ %s   ctx %s" % (tva + h - 3, extra, s, ctx))
