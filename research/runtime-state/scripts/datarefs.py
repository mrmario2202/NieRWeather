"""List every decoded code reference to .data addresses in [lo, hi).
Usage: python -I datarefs.py <exe> <lo-hex> <hi-hex>"""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from nier_pe import PEImage, decode
import numpy as np

pe = PEImage(sys.argv[1])
lo, hi = int(sys.argv[2], 16), int(sys.argv[3], 16)
s, e = pe.text_range()
n = e - s
buf = np.frombuffer(pe.img, dtype=np.uint8, count=n + 3, offset=s)
d = (buf[0:n].astype(np.int64) | (buf[1:n+1].astype(np.int64) << 8) | (buf[2:n+2].astype(np.int64) << 16) | (buf[3:n+3].astype(np.int64) << 24))
d = np.where(d >= 2**31, d - 2**32, d)
pos = np.arange(s, s + n, dtype=np.int64)
# target = pos + 4 + disp (+ imm size); allow up to +4 for trailing immediates
cands = set()
for extra in (0, 1, 2, 4):
    t = pos + 4 + extra + d
    for h in np.nonzero((t >= lo) & (t < hi))[0]:
        cands.add(int(s + h))
out = []
seen = set()
for p in sorted(cands):
    f = pe.func_containing(p)
    if not f:
        continue
    ip = f[0]
    try:
        while ip <= p:
            ins = decode(pe.img, ip)
            if ip <= p < ip + ins.length:
                if ins.disp_off is not None and ins.ip + ins.disp_off == p and ins.rip_target is not None and lo <= ins.rip_target < hi:
                    if ins.ip not in seen:
                        seen.add(ins.ip)
                        out.append((ins.rip_target, ins.ip, f[0], ins.bytes.hex(' ')))
                break
            ip += ins.length
    except ValueError:
        pass
for t, ip, fs, b in sorted(out):
    print(f"{t:#x} <- {ip:#x} (func {fs:#x})  {b}")
