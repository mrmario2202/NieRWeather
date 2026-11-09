# Read-only Platinum DAT unpacker. Usage: python -I dat.py <file.dat> <outdir> [list]
import sys, struct, os
def entries(d):
    assert d[:4] == b'DAT\0'
    n, fto, eto, nto, sto = struct.unpack('<IIIII', d[4:24])
    if n == 0: return []
    nlen = struct.unpack('<I', d[nto:nto+4])[0]
    out = []
    for i in range(n):
        off = struct.unpack('<I', d[fto+4*i:fto+4*i+4])[0]
        size = struct.unpack('<I', d[sto+4*i:sto+4*i+4])[0]
        nm = d[nto+4+i*nlen:nto+4+(i+1)*nlen].split(b'\0')[0].decode('utf-8','replace')
        out.append((nm, off, size))
    return out
if __name__ == '__main__':
    sys.stdout.reconfigure(encoding='utf-8')
    d = open(sys.argv[1], 'rb').read()
    for nm, off, size in entries(d):
        if len(sys.argv) > 3:
            print('%s\t%d' % (nm, size)); continue
        os.makedirs(sys.argv[2], exist_ok=True)
        open(os.path.join(sys.argv[2], nm), 'wb').write(d[off:off+size])
