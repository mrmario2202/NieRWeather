# Minimal read-only PE helper: headers, sections, RVA<->file offset, byte dumps.
import sys, struct, datetime
class PE:
    def __init__(self, path):
        self.f = open(path, 'rb'); self.data = self.f.read()
        d = self.data
        e_lfanew = struct.unpack_from('<I', d, 0x3c)[0]
        self.ts = struct.unpack_from('<I', d, e_lfanew + 8)[0]
        nsec = struct.unpack_from('<H', d, e_lfanew + 6)[0]
        optsz = struct.unpack_from('<H', d, e_lfanew + 20)[0]
        opt = e_lfanew + 24
        self.imagebase = struct.unpack_from('<Q', d, opt + 24)[0]
        self.sizeofimage = struct.unpack_from('<I', d, opt + 56)[0]
        self.checksum = struct.unpack_from('<I', d, opt + 64)[0]
        self.datadirs = [struct.unpack_from('<II', d, opt + 112 + 8*i) for i in range(16)]
        self.secs = []
        so = opt + optsz
        for i in range(nsec):
            name = d[so+40*i:so+40*i+8].rstrip(b'\0').decode(errors='replace')
            vsize, va, rawsize, rawptr = struct.unpack_from('<IIII', d, so+40*i+8)
            self.secs.append((name, va, vsize, rawptr, rawsize))
    def off(self, rva):
        for n, va, vs, rp, rs in self.secs:
            if va <= rva < va + max(vs, rs):
                return rp + (rva - va) if rva - va < rs else None
        return None
    def read(self, rva, n):
        o = self.off(rva); return self.data[o:o+n] if o is not None else None
    def rva_of_off(self, o):
        for n, va, vs, rp, rs in self.secs:
            if rp <= o < rp + rs: return va + (o - rp)
        return None
if __name__ == '__main__':
    p = PE(sys.argv[1])
    print('timestamp', hex(p.ts), datetime.datetime.utcfromtimestamp(p.ts))
    print('imagebase', hex(p.imagebase), 'sizeofimage', hex(p.sizeofimage), 'checksum', hex(p.checksum), 'filesize', len(p.data))
    for s in p.secs: print('  %-8s va=%08x vsize=%08x raw=%08x rawsize=%08x' % s)
    for a in sys.argv[2:]:
        rva = int(a, 16); b = p.read(rva, 24)
        print(hex(rva), b.hex(' ') if b else None)
