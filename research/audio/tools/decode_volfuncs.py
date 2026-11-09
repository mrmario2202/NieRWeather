"""Read-only: decode the RIP-relative float globals used around the Volume_* RTPC update code."""
import struct, sys, re
sys.path.insert(0, ".")
from xref_scan import load, off_to_rva
d, base, secs = load(sys.argv[1])
text = [s for s in secs if s[0] == ".text"][0]
_, tva, tvsz, traw, trsz = text
def rva2off(r):
    for n, va, vsz, raw, rsz in secs:
        if va <= r < va + max(vsz, rsz):
            return r - va + raw, n
    return None, None
for name, rva in [("Master",0x139e2f),("BGM",0x139fa3),("SE",0x140140),("Voice",0x140187),("Env",0x1401ce),
                  ("SE_init",0x13a835),("Voice_init",0x13a87f),("Env_init",0x13a8c5),("BGM_init",0x13a90b),("Master_init",0x148f74)]:
    off = rva - tva + traw
    win = d[off-30:off+70]
    print("==", name, hex(rva))
    # scan for movss/movaps rip-relative: f3 0f 10/11 modrm(mod00 rm101) disp32
    for m in re.finditer(rb"\xf3\x0f[\x10\x11]([\x05\x0d\x15\x1d\x25\x2d\x35\x3d])(....)", win, re.S):
        p = off - 30 + m.start()
        disp = struct.unpack("<i", m.group(2))[0]
        ins_rva = rva - 30 + m.start()
        target = ins_rva + 8 + disp
        toff, sec = rva2off(target)
        val = struct.unpack_from("<f", d, toff)[0] if toff is not None and toff < len(d) else None
        op = "load " if m.group(0)[2] == 0x10 else "store"
        reg = (m.group(1)[0] >> 3) & 7
        print("   %s xmm%d [RVA 0x%x sec %s] file-init=%r  (ins RVA 0x%x)" % (op, reg, target, sec, val, ins_rva))
    for m in re.finditer(rb"\xe8(....)", win, re.S):
        ins_rva = rva - 30 + m.start()
        tgt = ins_rva + 5 + struct.unpack("<i", m.group(1))[0]
        if tva <= tgt < tva + tvsz:
            print("   call -> RVA 0x%x (ins 0x%x)" % (tgt, ins_rva))
pe = struct.unpack_from("<I", d, 0x3C)[0]
dllch = struct.unpack_from("<H", d, pe + 24 + 70)[0]
print("ImageBase 0x%x DllCharacteristics 0x%x (DYNAMIC_BASE=%s)" % (base, dllch, bool(dllch & 0x40)))
for s in secs: print("  sec", s[0], hex(s[1]), hex(s[2]))
