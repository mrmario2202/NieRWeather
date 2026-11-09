"""Ad-hoc read-only explorer for NieRAutomata.exe.

  python -I explore.py <exe> xref "<string>" [ctx_before] [ctx_after]
  python -I explore.py <exe> xrefrva <rva-hex> [ctx_before] [ctx_after]
  python -I explore.py <exe> dis <rva-hex> [count]
  python -I explore.py <exe> func <rva-hex>          (disassemble the whole .pdata function)
  python -I explore.py <exe> rtti "<.?AV...@@>"      (find vftable(s) for an RTTI type name)

Prints a raw-hex listing (no mnemonics) with RIP-relative and branch targets
resolved to RVAs, plus the string at the target if it looks like one.
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from nier_pe import PEImage, decode, rip_refs_fast  # noqa: E402


def annotate(pe, ins):
    s = repr(ins)
    t = ins.rip_target if ins.rip_target is not None else ins.rel_target
    if t is not None and 0 <= t < len(pe.img):
        sec = pe.section_of(t)
        s += f" [{sec}]"
        if sec in (".rdata", ".data"):
            txt = pe.cstr(t, 64)
            if len(txt) >= 3 and all(32 <= ord(c) < 127 for c in txt):
                s += f' "{txt}"'
        if sec == ".text" and pe.is_func_start(t):
            s += " <func>"
    return s


def insn_covering(pe, rva):
    """Linear-decode from the containing function start to find the instruction covering rva."""
    f = pe.func_containing(rva)
    if not f:
        return None, None
    ip = f[0]
    prev = []
    try:
        while ip <= rva:
            ins = decode(pe.img, ip)
            if ip <= rva < ip + ins.length:
                return ins, f
            prev.append(ins)
            ip += ins.length
    except ValueError:
        return None, f
    return None, f


def listing(pe, f, center_ip, before=8, after=16):
    ip = f[0]
    allins = []
    try:
        while ip < f[1]:
            ins = decode(pe.img, ip)
            allins.append(ins)
            ip += ins.length
    except ValueError:
        pass
    idx = next((i for i, x in enumerate(allins) if x.ip == center_ip), None)
    if idx is None:
        return
    for x in allins[max(0, idx - before): idx + after + 1]:
        mark = ">>" if x.ip == center_ip else "  "
        print(mark, annotate(pe, x))


def xref_rva(pe, target, before, after):
    refs = rip_refs_fast(pe, target)
    print(f"target {target:#x} ({pe.section_of(target)}): {len(refs)} raw disp32 refs")
    for r in refs[:40]:
        ins, f = insn_covering(pe, r)
        if ins is None or ins.disp_off is None or ins.ip + ins.disp_off != r:
            continue
        print(f"--- ref in insn {ins.ip:#x} func {f[0]:#x}-{f[1]:#x}")
        listing(pe, f, ins.ip, before, after)


def main():
    pe = PEImage(sys.argv[1])
    cmd = sys.argv[2]
    if cmd == "xref":
        s = sys.argv[3]
        before = int(sys.argv[4]) if len(sys.argv) > 4 else 6
        after = int(sys.argv[5]) if len(sys.argv) > 5 else 12
        for sr in pe.find_string(s):
            print(f'string "{s}" at {sr:#x}')
            xref_rva(pe, sr, before, after)
    elif cmd == "xrefrva":
        before = int(sys.argv[4]) if len(sys.argv) > 4 else 6
        after = int(sys.argv[5]) if len(sys.argv) > 5 else 12
        xref_rva(pe, int(sys.argv[3], 16), before, after)
    elif cmd == "dis":
        ip = int(sys.argv[3], 16)
        n = int(sys.argv[4]) if len(sys.argv) > 4 else 30
        for _ in range(n):
            ins = decode(pe.img, ip)
            print("  ", annotate(pe, ins))
            ip += ins.length
    elif cmd == "func":
        rva = int(sys.argv[3], 16)
        f = pe.func_containing(rva)
        print(f"func {f[0]:#x}-{f[1]:#x}")
        ip = f[0]
        while ip < f[1]:
            try:
                ins = decode(pe.img, ip)
            except ValueError as e:
                print("   <data>", e)
                break
            print("  ", annotate(pe, ins))
            ip += ins.length
    elif cmd == "rtti":
        name = sys.argv[3]
        for td in pe.find_string(name, exact=False):
            tdesc = td - 0x10  # TypeDescriptor: vftable ptr, spare, name
            # COL references TypeDescriptor by RVA at +0x0C
            for col in pe.find_bytes(struct.pack("<I", tdesc), limit=20):
                col_start = col - 0x0C
                if pe.u32(col_start) != 1:  # signature 1 on x64
                    continue
                # vftable[-1] == absolute VA of COL
                va = pe.image_base + col_start
                for p in pe.find_bytes(struct.pack("<Q", va), limit=10):
                    print(f"{name}: TypeDescriptor {tdesc:#x} COL {col_start:#x} vftable {p + 8:#x} "
                          f"(offset-in-class {pe.u32(col_start + 4):#x})")


if __name__ == "__main__":
    main()
