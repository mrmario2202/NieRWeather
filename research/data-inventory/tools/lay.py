"""Minimal NieR:Automata Layout.lay reader (read-only).

Header: 'LAY\\0', f32 version, u32 assetsOff, u32 assetCount, u32 instOff, u32 instCount,
u32 extraOff, u32 extraCount. Assets: 4-byte ids ('bg' + u16). Instances: 0x70 bytes each,
char name[32], f32 pos[3], rot[3], scale[3], ...

    python -I lay.py <Layout.lay> [...]
"""
import struct
import sys


def parse_lay(b):
    if b[:4] != b"LAY\0":
        raise ValueError("not LAY")
    ver, a_off, a_n, i_off, i_n, x_off, x_n = struct.unpack_from("<f6I", b, 4)
    assets = []
    for k in range(a_n):
        raw = b[a_off + 4 * k:a_off + 4 * k + 4]
        assets.append(raw[:2].decode("ascii", "replace") + "%04x" % struct.unpack_from("<H", raw, 2)[0])
    inst = []
    for k in range(i_n):
        p = i_off + 0x70 * k
        name = b[p:p + 32].split(b"\0", 1)[0].decode("ascii", "replace")
        vals = struct.unpack_from("<9f", b, p + 32)
        inst.append((name, vals[0:3], vals[3:6], vals[6:9]))
    return ver, assets, inst, (x_off, x_n)


if __name__ == "__main__":
    for path in sys.argv[1:]:
        b = open(path, "rb").read()
        ver, assets, inst, extra = parse_lay(b)
        print("# %s version=%.2f assets=%s instances=%d extra=%s" % (path, ver, ",".join(assets), len(inst), extra))
        for name, pos, rot, sc in inst:
            print("%s\tpos=(%.1f,%.1f,%.1f)\tscale=(%.2f,%.2f,%.2f)" % (name, *pos, *sc))
