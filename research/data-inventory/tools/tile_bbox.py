"""World-grid tile bounding boxes from the WMB3 header inside every wd*/g*.dtt (read-only).

WMB3 header: 'WMB3', u32 version, u32 unk, i16 flags, i16 refBone, f32 bbox[6] at 0x10
(bbox = min xyz, max xyz in world units).
usage: python -I tile_bbox.py <game_data_dir> <cpk_files.tsv> <out.tsv>
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from cpk import CPK  # noqa: E402


def dat_entries_partial(f, base):
    f.seek(base)
    h = f.read(32)
    if h[:4] != b"DAT\0":
        return []
    n, o_off, o_ext, o_name, o_size, o_hash, _ = struct.unpack_from("<7I", h, 4)
    f.seek(base + o_off)
    offs = struct.unpack("<%dI" % n, f.read(4 * n))
    f.seek(base + o_size)
    sizes = struct.unpack("<%dI" % n, f.read(4 * n))
    f.seek(base + o_name)
    nlen = struct.unpack("<I", f.read(4))[0]
    raw = f.read(n * nlen)
    names = [raw[i * nlen:(i + 1) * nlen].split(b"\0", 1)[0].decode("ascii", "replace") for i in range(n)]
    return list(zip(names, offs, sizes))


def main():
    data_dir, tsv, out = sys.argv[1:4]
    want = {}
    for line in open(tsv, encoding="utf-8").read().splitlines()[1:]:
        cpk, path = line.split("\t")[:2]
        if path.startswith("wd") and path.endswith(".dtt"):
            want.setdefault(cpk, []).append(path)
    rows = []
    for cpk, paths in sorted(want.items()):
        c = CPK(os.path.join(data_dir, cpk))
        ents = {e.path: e for e in c.files}
        for p in paths:
            e = ents[p]
            if e.compressed:
                b = c.read(e)
                import io
                f, base = io.BytesIO(b), 0
            else:
                f, base = c.f, e.offset
            for name, off, size in dat_entries_partial(f, base):
                if name.endswith(".wmb"):
                    f.seek(base + off)
                    h = f.read(0x28)
                    if h[:4] != b"WMB3":
                        continue
                    bb = struct.unpack_from("<6f", h, 0x10)
                    rows.append((p.split("/")[-1][:-4], p.split("/")[0], cpk) + bb)
    with open(out, "w", encoding="utf-8") as o:
        o.write("tile\tdir\tcpk\tminx\tminy\tminz\tmaxx\tmaxy\tmaxz\n")
        for r in sorted(rows):
            o.write("%s\t%s\t%s\t%.1f\t%.1f\t%.1f\t%.1f\t%.1f\t%.1f\n" % r)
    print(len(rows), "tiles")


if __name__ == "__main__":
    main()
