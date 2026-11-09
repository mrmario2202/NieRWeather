import sys, os, struct
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pe import PE
p = PE(sys.argv[1]); d = p.data
rva, size = p.datadirs[0]
if not rva: print('no exports'); sys.exit()
o = p.off(rva)
(chars, ts, maj, mnr, name, base, nfun, nnames, eat, enpt, eot) = struct.unpack_from('<IIHHIIIIIII', d, o)
print('dll name', d[p.off(name):p.off(name)+64].split(b'\0')[0], 'nfun', nfun, 'nnames', nnames)
for i in range(nnames):
    nrva = struct.unpack_from('<I', d, p.off(enpt) + 4*i)[0]
    ordi = struct.unpack_from('<H', d, p.off(eot) + 2*i)[0]
    frva = struct.unpack_from('<I', d, p.off(eat) + 4*ordi)[0]
    print(' ', d[p.off(nrva):p.off(nrva)+80].split(b'\0')[0].decode(), hex(frva))
