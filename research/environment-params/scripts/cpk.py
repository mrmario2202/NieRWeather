# Minimal read-only CRI CPK reader (list / extract by glob) with CRILAYLA support.
# Usage: python -I cpk.py list  <file.cpk> [glob]
#        python -I cpk.py extract <file.cpk> <glob> <outdir>
import sys, struct, fnmatch, os

def read_utf(buf):
    assert buf[:4] == b'@UTF', buf[:4]
    tsize = struct.unpack('>I', buf[4:8])[0]
    t = buf[8:8 + tsize]
    rows_off, str_off, data_off, name_off = struct.unpack('>IIII', t[0:16])
    ncols, rowlen = struct.unpack('>HH', t[16:20])
    nrows = struct.unpack('>I', t[20:24])[0]
    def cstr(o):
        s = str_off + o
        e = t.index(b'\0', s)
        return t[s:e].decode('utf-8', 'replace')
    def readval(typ, p):
        if typ in (0, 1): return (t[p] if typ == 0 else struct.unpack('b', t[p:p+1])[0]), p + 1
        if typ in (2, 3): return struct.unpack('>H' if typ == 2 else '>h', t[p:p+2])[0], p + 2
        if typ in (4, 5): return struct.unpack('>I' if typ == 4 else '>i', t[p:p+4])[0], p + 4
        if typ in (6, 7): return struct.unpack('>Q' if typ == 6 else '>q', t[p:p+8])[0], p + 8
        if typ == 8: return struct.unpack('>f', t[p:p+4])[0], p + 4
        if typ == 0xA: return cstr(struct.unpack('>I', t[p:p+4])[0]), p + 4
        if typ == 0xB:
            o, l = struct.unpack('>II', t[p:p+8]); return t[data_off + o:data_off + o + l], p + 8
        raise ValueError('type %x' % typ)
    cols = []
    p = 24
    for _ in range(ncols):
        flags = t[p]; p += 1
        name = cstr(struct.unpack('>I', t[p:p+4])[0]); p += 4
        storage, typ = flags & 0xF0, flags & 0x0F
        const = None
        if storage in (0x30, 0x70):
            const, p = readval(typ, p)
        cols.append((name, storage, typ, const))
    rows = []
    for r in range(nrows):
        p = rows_off + r * rowlen
        row = {}
        for name, storage, typ, const in cols:
            if storage == 0x50:
                row[name], p = readval(typ, p)
            elif storage in (0x30, 0x70):
                row[name] = const
            else:
                row[name] = None
        rows.append(row)
    return rows

def crilayla(src, usize):
    # CRILAYLA: header 'CRILAYLA', u32 uncompressed size, u32 compressed size, data, 0x100 raw header bytes at end
    us, cs = struct.unpack('<II', src[8:16])
    prefix = src[16 + cs:16 + cs + 0x100]
    out = bytearray(us + 0x100)
    out[:0x100] = prefix
    comp = src[16:16 + cs]
    # reference implementations read bytes backwards, bits MSB first
    data = comp[::-1]
    pos = [0]
    def gb(n):
        v = 0
        for _ in range(n):
            byte = data[pos[0] >> 3]
            v = (v << 1) | ((byte >> (7 - (pos[0] & 7))) & 1)
            pos[0] += 1
        return v
    outpos = us - 1 + 0x100
    outbuf = out
    end = 0x100
    while outpos >= end:
        if gb(1):
            off = gb(13) + 3
            length = 3
            for nb in (2, 3, 5, 8):
                l = gb(nb); length += l
                if l != (1 << nb) - 1: break
            else:
                while True:
                    l = gb(8); length += l
                    if l != 0xFF: break
            for _ in range(length):
                outbuf[outpos] = outbuf[outpos + off]
                outpos -= 1
        else:
            outbuf[outpos] = gb(8)
            outpos -= 1
    return bytes(outbuf)

def toc(path):
    f = open(path, 'rb')
    hdr = f.read(0x800)
    assert hdr[:4] == b'CPK ', 'not cpk'
    h = read_utf(hdr[0x10:])[0]
    tocoff = h['TocOffset']; contoff = h['ContentOffset']
    f.seek(tocoff); th = f.read(0x10)
    assert th[:4] == b'TOC '
    tsz = struct.unpack('<Q', th[8:16])[0]
    tb = f.read(tsz)
    rows = read_utf(tb)
    base = min(tocoff, contoff) if contoff else tocoff
    for r in rows:
        r['_abs'] = base + r['FileOffset']
        r['_path'] = (r['DirName'] + '/' if r['DirName'] else '') + r['FileName']
    return f, h, rows

def main():
    sys.stdout.reconfigure(encoding='utf-8')
    cmd, path = sys.argv[1], sys.argv[2]
    f, h, rows = toc(path)
    pat = sys.argv[3] if len(sys.argv) > 3 else '*'
    if cmd == 'list':
        for r in rows:
            if fnmatch.fnmatch(r['_path'], pat):
                print('%s\t%d\t%d' % (r['_path'], r['FileSize'], r['ExtractSize'] or r['FileSize']))
    elif cmd == 'extract':
        outdir = sys.argv[4]
        for r in rows:
            if fnmatch.fnmatch(r['_path'], pat):
                f.seek(r['_abs']); d = f.read(r['FileSize'])
                if d[:8] == b'CRILAYLA':
                    d = crilayla(d, r['ExtractSize'])
                op = os.path.join(outdir, r['_path'])
                os.makedirs(os.path.dirname(op), exist_ok=True)
                open(op, 'wb').write(d)
                print('extracted', r['_path'], len(d))

if __name__ == '__main__':
    main()
