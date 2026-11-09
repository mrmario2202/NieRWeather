# Read-only static helpers for a PE32+ image (no execution, no disassembler).
#   python -I pe.py <exe> str <text>              -> RVA(s) of an ASCII string (NUL-terminated match)
#   python -I pe.py <exe> xref <rva_hex>          -> RIP-relative code refs (disp32 ending the insn) + containing function
#   python -I pe.py <exe> ptr <rva_hex>           -> absolute 8-byte VA pointers to rva in non-code sections
#   python -I pe.py <exe> func <rva_hex>          -> .pdata function bounds containing rva
#   python -I pe.py <exe> dump <rva_hex> <len>    -> hex dump at rva
#   python -I pe.py <exe> aob "48 8B ?? ..."      -> pattern scan in .text (prints RVAs)
import sys, struct, bisect
import numpy as np

class PE:
    def __init__(self, path):
        self.d = open(path, 'rb').read()
        d = self.d
        pe = struct.unpack_from('<I', d, 0x3c)[0]
        nsec = struct.unpack_from('<H', d, pe + 6)[0]
        optsz = struct.unpack_from('<H', d, pe + 20)[0]
        opt = pe + 24
        self.base = struct.unpack_from('<Q', d, opt + 24)[0]
        self.ts = struct.unpack_from('<I', d, pe + 8)[0]
        ddir = opt + 112
        self.exc_rva, self.exc_size = struct.unpack_from('<II', d, ddir + 3 * 8)
        self.secs = []
        so = opt + optsz
        for i in range(nsec):
            name = d[so + 40 * i: so + 40 * i + 8].rstrip(b'\0').decode()
            vs, va, rs, ra = struct.unpack_from('<IIII', d, so + 40 * i + 8)
            self.secs.append((name, va, vs, ra, rs))
        self._funcs = None

    def sec(self, name):
        for s in self.secs:
            if s[0] == name: return s
    def off2rva(self, off):
        for n, va, vs, ra, rs in self.secs:
            if ra <= off < ra + rs: return off - ra + va
    def rva2off(self, rva):
        for n, va, vs, ra, rs in self.secs:
            if va <= rva < va + max(vs, rs): return rva - va + ra
    def read(self, rva, n):
        o = self.rva2off(rva); return self.d[o:o + n]

    def funcs(self):
        if self._funcs is None:
            o = self.rva2off(self.exc_rva)
            arr = np.frombuffer(self.d, dtype='<u4', count=self.exc_size // 4, offset=o).reshape(-1, 3)
            arr = arr[np.argsort(arr[:, 0])]
            self._funcs = arr
        return self._funcs
    def func_of(self, rva):
        f = self.funcs()
        i = np.searchsorted(f[:, 0], rva, side='right') - 1
        if i >= 0 and f[i, 0] <= rva < f[i, 1]:
            # walk chained unwind info to the primary entry
            return int(f[i, 0]), int(f[i, 1])
        return None

    def find_str(self, s):
        b = s.encode() + b'\0'
        out = []; i = self.d.find(b)
        while i != -1:
            if i == 0 or self.d[i - 1] == 0:
                out.append(self.off2rva(i))
            i = self.d.find(b, i + 1)
        return out

    def xrefs(self, target, secname='.text'):
        n, va, vs, ra, rs = self.sec(secname)
        buf = np.frombuffer(self.d, dtype=np.uint8, count=rs, offset=ra)
        res = []
        for k in range(4):
            cnt = (rs - k) // 4
            v = np.frombuffer(self.d, dtype='<i4', count=cnt, offset=ra + k)
            pos = np.arange(cnt, dtype=np.int64) * 4 + k  # offset within section of disp
            rip_next = va + pos + 4
            hit = np.nonzero(rip_next + v.astype(np.int64) == target)[0]
            res.extend((va + pos[hit]).tolist())
        return sorted(res)

    def ptrs(self, target):
        va_t = self.base + target
        needle = struct.pack('<Q', va_t)
        out = []; i = self.d.find(needle)
        while i != -1:
            out.append(self.off2rva(i)); i = self.d.find(needle, i + 1)
        return out

    def aob(self, pat, secname='.text', limit=50):
        toks = pat.split()
        n, va, vs, ra, rs = self.sec(secname)
        data = self.d[ra:ra + rs]
        # anchor on longest fixed run
        runs, cur, start = [], [], 0
        for i, t in enumerate(toks):
            if '?' in t:
                if cur: runs.append((start, bytes(cur))); cur = []
            else:
                if not cur: start = i
                cur.append(int(t, 16))
        if cur: runs.append((start, bytes(cur)))
        a_off, anchor = max(runs, key=lambda r: len(r[1]))
        out = []; i = data.find(anchor)
        while i != -1 and len(out) < limit:
            s = i - a_off
            if s >= 0 and all('?' in t or data[s + j] == int(t, 16) for j, t in enumerate(toks)):
                out.append(va + s)
            i = data.find(anchor, i + 1)
        return out

def main():
    pe = PE(sys.argv[1]); cmd = sys.argv[2]
    if cmd == 'str':
        for r in pe.find_str(sys.argv[3]): print(hex(r))
    elif cmd == 'xref':
        t = int(sys.argv[3], 16)
        for r in pe.xrefs(t):
            f = pe.func_of(r)
            ins = pe.read(r - 3, 7).hex(' ')
            print(hex(r - 3), ins, 'func', (hex(f[0]), hex(f[1])) if f else None)
    elif cmd == 'ptr':
        for r in pe.ptrs(int(sys.argv[3], 16)): print(hex(r))
    elif cmd == 'func':
        f = pe.func_of(int(sys.argv[3], 16)); print(f and (hex(f[0]), hex(f[1])))
    elif cmd == 'dump':
        r = int(sys.argv[3], 16); n = int(sys.argv[4], 0)
        b = pe.read(r, n)
        for i in range(0, n, 16): print(hex(r + i), b[i:i + 16].hex(' '))
    elif cmd == 'aob':
        for r in pe.aob(sys.argv[3]): print(hex(r))
    elif cmd == 'info':
        print('base', hex(pe.base), 'ts', hex(pe.ts))
        for s in pe.secs: print(s[0], hex(s[1]), hex(s[2]), hex(s[3]), hex(s[4]))

if __name__ == '__main__':
    main()
