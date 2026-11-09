"""List .pdata functions near an RVA and the .data/.rdata targets they reference.
Usage: python -I near.py <exe> <rva-hex> [radius-hex] [data_lo-hex data_hi-hex]"""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from nier_pe import PEImage, decode

pe = PEImage(sys.argv[1])
c = int(sys.argv[2], 16)
rad = int(sys.argv[3], 16) if len(sys.argv) > 3 else 0x400
lo = int(sys.argv[4], 16) if len(sys.argv) > 4 else 0
hi = int(sys.argv[5], 16) if len(sys.argv) > 5 else 1 << 40
for (b, e) in pe.funcs:
    if b < c - rad or b > c + rad:
        continue
    refs = []
    ip = b
    try:
        while ip < e:
            ins = decode(pe.img, ip)
            t = ins.rip_target
            if t is not None and lo <= t < hi and pe.section_of(t) in ('.data', '.rdata'):
                refs.append(f"{t:#x}")
            ip += ins.length
    except ValueError:
        pass
    print(f"func {b:#x}-{e:#x} size {e-b:#x} refs {refs[:12]}")
