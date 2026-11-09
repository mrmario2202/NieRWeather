"""Parse RDEF (reflection) chunks of DXBC blobs in extracted shader .dat files.
Usage: python -I rdef.py <extracted/shaders dir> [filter-substring]"""
import sys, os, struct, re
from collections import defaultdict

def cstr(b, o):
    e = b.index(b'\0', o); return b[o:e].decode('ascii', 'replace')

def parse_rdef(blob):
    n = struct.unpack_from('<I', blob, 28)[0]
    chunks = {}
    for i in range(n):
        off = struct.unpack_from('<I', blob, 32 + 4*i)[0]
        chunks[blob[off:off+4]] = (off + 8, struct.unpack_from('<I', blob, off+4)[0])
    if b'RDEF' not in chunks: return None
    o, sz = chunks[b'RDEF']; r = blob[o:o+sz]
    ncb, cboff, nbind, bindoff, ver, flags, creator = struct.unpack_from('<IIIIIII', r, 0)
    ptype = ver >> 16
    binds = []
    for i in range(nbind):
        name_off, typ, rtype, dim, nsamp, bpoint, bcount, bflags = struct.unpack_from('<IIIIIIII', r, bindoff + 32*i)
        binds.append((cstr(r, name_off), typ, bpoint, bcount))
    cbs = []
    for i in range(ncb):
        name_off, nvars, varoff, size, cflags, ctype = struct.unpack_from('<IIIIII', r, cboff + 24*i)
        vars_ = []
        stride = 40 if (ver & 0xFFFF) >= 0x500 else 24
        for v in range(nvars):
            vn, vstart, vsize, vflags, vtype = struct.unpack_from('<IIIII', r, varoff + stride*v)
            # type info
            cls, typ, rows, cols, elems, members = struct.unpack_from('<HHHHHH', r, vtype)
            vars_.append((cstr(r, vn), vstart, vsize, cls, rows, cols, elems))
        cbs.append((cstr(r, name_off), size, vars_))
    return {'binds': binds, 'cbs': cbs, 'creator': cstr(r, creator), 'ver': ver}

def main():
    d = sys.argv[1]; filt = sys.argv[2].lower() if len(sys.argv) > 2 else None
    rows = [l.rstrip('\n').split('\t') for l in open(os.path.join(d, 'shader_hashes.tsv'))][1:]
    cache = {}
    cb_usage = defaultdict(set); cb_layout = {}
    creators = defaultdict(int); unnamed = 0
    for cont, off, size, typ, model, h in rows:
        if cont not in cache: cache[cont] = open(os.path.join(d, cont), 'rb').read()
        blob = cache[cont][int(off):int(off)+int(size)]
        info = parse_rdef(blob)
        if not info: unnamed += 1; continue
        creators[info['creator']] += 1
        slot = {b[0]: b[2] for b in info['binds'] if b[1] == 0}  # D3D_SIT_CBUFFER = 0
        for name, cbsize, vars_ in info['cbs']:
            key = (name, slot.get(name, -1), cbsize)
            cb_usage[key].add(typ)
            cb_layout.setdefault(key, vars_)
        if filt and h == filt:
            print('==', cont, off, typ, model, h)
            for b in info['binds']: print('  bind', b)
            for name, cbsize, vars_ in info['cbs']:
                print('  cbuffer', name, 'b%d' % slot.get(name, -1), cbsize)
                for v in vars_: print('     ', v)
    print('creators', dict(creators), 'no RDEF', unnamed)
    for key in sorted(cb_usage, key=lambda k: (k[1], k[0])):
        print('cbuffer %-28s b%-3d size=%-6d used_by=%s nvars=%d' % (key[0], key[1], key[2], ','.join(sorted(cb_usage[key])), len(cb_layout[key])))
    if filt == 'layouts':
        for key in sorted(cb_usage, key=lambda k: (k[1], k[0])):
            print('\n### cbuffer', key)
            for v in cb_layout[key]: print('   %-40s off=%-5d size=%-5d class=%d %dx%d elems=%d' % v)

main()
