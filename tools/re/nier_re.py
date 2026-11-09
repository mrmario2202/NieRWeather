"""Small static-analysis helper for NieRAutomata.exe (read-only).

Usage:
  python -I nier_re.py xref <rva_hex>            # code sites that reference an RVA via rip-relative operands
  python -I nier_re.py dis <rva_hex> [count]     # disassemble from an RVA
  python -I nier_re.py func <rva_hex>            # disassemble the whole function containing RVA (via .pdata)
  python -I nier_re.py str <text>                # find RVA(s) of an ASCII string
  python -I nier_re.py sig "<hex with ?>"        # find signature matches (RVA)
"""
import sys, struct, bisect
import pefile
from capstone import Cs, CS_ARCH_X86, CS_MODE_64
from capstone.x86 import X86_OP_MEM, X86_REG_RIP

EXE = r"C:\Program Files (x86)\Steam\steamapps\common\NieRAutomata\NieRAutomata.exe"

pe = pefile.PE(EXE, fast_load=True)
pe.parse_data_directories(directories=[pefile.DIRECTORY_ENTRY['IMAGE_DIRECTORY_ENTRY_EXCEPTION']])
image = pe.get_memory_mapped_image()
text = next(s for s in pe.sections if s.Name.rstrip(b'\0') == b'.text')
TEXT_START = text.VirtualAddress
TEXT_END = text.VirtualAddress + text.Misc_VirtualSize
md = Cs(CS_ARCH_X86, CS_MODE_64)
md.detail = True

funcs = sorted((e.struct.BeginAddress, e.struct.EndAddress) for e in pe.DIRECTORY_ENTRY_EXCEPTION)
starts = [f[0] for f in funcs]


def func_of(rva):
    i = bisect.bisect_right(starts, rva) - 1
    if i >= 0 and funcs[i][0] <= rva < funcs[i][1]:
        return funcs[i]
    return None


def dis(rva, count=40, end=None):
    code = image[rva:(end if end else rva + count * 15)]
    out = []
    for ins in md.disasm(code, rva):
        out.append(ins)
        if end is None and len(out) >= count:
            break
    return out


def fmt(ins):
    extra = ''
    for op in ins.operands:
        if op.type == X86_OP_MEM and op.mem.base == X86_REG_RIP:
            tgt = ins.address + ins.size + op.mem.disp
            extra = f'   ; -> {tgt:#x}'
            s = image[tgt:tgt + 48].split(b'\0')[0]
            if len(s) >= 4 and all(32 <= c < 127 for c in s):
                extra += f' "{s.decode()}"'
    return f'{ins.address:#010x}: {ins.mnemonic:8s} {ins.op_str}{extra}'


def find_bytes(pat):
    toks = pat.split()
    first_fixed = next(i for i, t in enumerate(toks) if t not in ('?', '??'))
    needle = bytes(int(t, 16) for t in toks[first_fixed:first_fixed + 1])
    data = image
    res = []
    i = data.find(needle, TEXT_START)
    while i != -1 and i < TEXT_END:
        st = i - first_fixed
        ok = True
        for k, t in enumerate(toks):
            if t in ('?', '??'):
                continue
            if data[st + k] != int(t, 16):
                ok = False
                break
        if ok:
            res.append(st)
        i = data.find(needle, i + 1)
    return res


def xref(target):
    """Brute-force: scan .text for 4-byte rel32 values that resolve to target for common rip-relative encodings."""
    hits = []
    data = image
    for p in range(TEXT_START, TEXT_END - 4):
        disp = struct.unpack_from('<i', data, p)[0]
        # instruction end is at p+4 (+imm sizes for some forms); try 0,1,4 extra bytes
        for extra in (0, 1, 2, 4):
            if p + 4 + extra + disp == target:
                hits.append(p)
                break
    # validate by disassembling from a few bytes back
    good = set()
    for p in hits:
        for back in range(1, 8):
            st = p - back
            for ins in md.disasm(image[st:st + 16], st):
                for op in ins.operands:
                    if op.type == X86_OP_MEM and op.mem.base == X86_REG_RIP and ins.address + ins.size + op.mem.disp == target:
                        good.add(ins.address)
                break
    return sorted(good)


def main():
    cmd = sys.argv[1]
    if cmd == 'xref':
        t = int(sys.argv[2], 16)
        for a in xref(t):
            f = func_of(a)
            print(f'{a:#x}  func {f[0]:#x}-{f[1]:#x}' if f else f'{a:#x}  (no func)')
    elif cmd == 'dis':
        a = int(sys.argv[2], 16)
        n = int(sys.argv[3]) if len(sys.argv) > 3 else 40
        for ins in dis(a, n):
            print(fmt(ins))
    elif cmd == 'func':
        a = int(sys.argv[2], 16)
        f = func_of(a)
        print(f'function {f[0]:#x}-{f[1]:#x}')
        for ins in dis(f[0], end=f[1]):
            print(fmt(ins))
    elif cmd == 'str':
        s = sys.argv[2].encode() + b'\0'
        i = image.find(s)
        while i != -1:
            print(f'{i:#x}')
            i = image.find(s, i + 1)
    elif cmd == 'sig':
        for a in find_bytes(sys.argv[2]):
            print(f'{a:#x}')


if __name__ == '__main__':
    main()
