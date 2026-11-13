"""Extract shader*.dat from data000.cpk (read-only), find DXBC blobs, compute SK-style CRC32C hashes.
Usage: python -I shader_hashes.py <data000.cpk> <outdir> [hash ...]"""
import sys, os, struct, re, fnmatch
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'data-inventory', 'tools'))
from cpk import CPK
import dat as datmod

POLY = 0x82F63B78
TABLE = []
for i in range(256):
    c = i
    for _ in range(8):
        c = (c >> 1) ^ POLY if c & 1 else c >> 1
    TABLE.append(c)
def crc32c(b, crc=0):
    crc ^= 0xFFFFFFFF
    t = TABLE
    for x in b:
        crc = t[(crc ^ x) & 0xFF] ^ (crc >> 8)
    return crc ^ 0xFFFFFFFF

def shader_type(blob):
    # find SHDR/SHEX chunk, version token: program type in bits 16..31
    n = struct.unpack_from('<I', blob, 28)[0]
    for i in range(n):
        off = struct.unpack_from('<I', blob, 32 + 4*i)[0]
        fourcc = blob[off:off+4]
        if fourcc in (b'SHDR', b'SHEX'):
            ver = struct.unpack_from('<I', blob, off + 8)[0]
            ptype = ver >> 16
            return {0:'ps',1:'vs',2:'gs',3:'hs',4:'ds',5:'cs'}.get(ptype, '?%d' % ptype), (ver >> 4) & 0xF, ver & 0xF
    return '??', 0, 0

def main():
    cpk_path, outdir = sys.argv[1], sys.argv[2]
    wanted = set(int(h, 16) for h in sys.argv[3:])
    os.makedirs(outdir, exist_ok=True)
    c = CPK(cpk_path)
    rows = []
    for e in c.files:
        if not fnmatch.fnmatch(e.path.lower(), 'shader*.dat') and not fnmatch.fnmatch(e.path.lower(), '*shadereff*.dat'):
            continue
        data = c.read(e)
        open(os.path.join(outdir, os.path.basename(e.path)), 'wb').write(data)
        for m in re.finditer(b'DXBC', data):
            o = m.start()
            if o + 32 > len(data): continue
            one, size = struct.unpack_from('<II', data, o + 20)
            if one != 1 or size < 32 or o + size > len(data): continue
            blob = data[o:o+size]
            h = crc32c(blob)
            st, mj, mn = shader_type(blob)
            rows.append((e.path, o, size, st, '%d_%d' % (mj, mn), h))
    with open(os.path.join(outdir, 'shader_hashes.tsv'), 'w') as f:
        f.write('container\toffset\tsize\ttype\tmodel\tcrc32c\n')
        for r in rows:
            f.write('%s\t%d\t%d\t%s\t%s\t%08x\n' % r)
    from collections import Counter
    print('blobs', len(rows), Counter((r[0], r[3]) for r in rows))
    for w in wanted:
        hits = [r for r in rows if r[5] == w]
        print('%08x' % w, 'FOUND' if hits else 'not found', [(r[0], r[1], r[3]) for r in hits])

main()
