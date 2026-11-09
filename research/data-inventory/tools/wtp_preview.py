"""Extract textures from a WTA (WTB header) + WTP pair inside CPK DAT/DTT and write DDS + PNG previews.
Needs Pillow (use the venv in this folder: venv/Scripts/python.exe -I tools/wtp_preview.py ...). Read-only.

usage: python wtp_preview.py <game_data_dir> <cpk_files.tsv> <outdir> <dat_path> <dtt_path> <stem> [<stem> ...]
  e.g. ... core/coreeff.dat core/coreeff.dtt 047 389    (looks for <stem>.wta in the DAT, <stem>.wtp in the DTT)
       ... effect/texture/047.wta effect/texture/047.wtp -   (stand-alone files; stem '-')
"""
import io
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from cpk import CPK  # noqa: E402
from dat import parse_dat  # noqa: E402


def wta_table(b):
    if b[:4] != b"WTB\0":
        raise ValueError("not WTB")
    unk, n, o_off, o_size, o_flag, o_idx, o_info = struct.unpack_from("<i i 5I", b, 4)
    offs = struct.unpack_from("<%dI" % n, b, o_off)
    sizes = struct.unpack_from("<%dI" % n, b, o_size)
    flags = struct.unpack_from("<%dI" % n, b, o_flag)
    ids = struct.unpack_from("<%dI" % n, b, o_idx) if o_idx else [0] * n
    return list(zip(offs, sizes, flags, ids))


def dds_info(d):
    h, w = struct.unpack_from("<II", d, 12)
    fourcc = d[84:88]
    fmt = fourcc.decode("ascii", "replace")
    if fourcc == b"DX10":
        fmt = "DX10:%d" % struct.unpack_from("<I", d, 128)[0]
    mips = struct.unpack_from("<I", d, 28)[0]
    return w, h, fmt, mips


def main():
    data_dir, tsv, out, dat_p, dtt_p = sys.argv[1:6]
    stems = sys.argv[6:]
    idx = {}
    for line in open(tsv, encoding="utf-8").read().splitlines()[1:]:
        cpk, path = line.split("\t")[:2]
        idx[path] = cpk
    cache = {}

    def load(path):
        if path not in cache:
            c = CPK(os.path.join(data_dir, idx[path]))
            e = [x for x in c.files if x.path == path][0]
            cache[path] = c.read(e)
        return cache[path]

    try:
        from PIL import Image
    except ImportError:
        Image = None
    os.makedirs(out, exist_ok=True)
    for stem in stems:
        if stem == "-":
            wta, wtp, label = load(dat_p), load(dtt_p), os.path.basename(dat_p).split(".")[0]
        else:
            wta = wtp = None
            for n, o, s in parse_dat(load(dat_p)):
                if n == stem + ".wta":
                    wta = load(dat_p)[o:o + s]
            for n, o, s in parse_dat(load(dtt_p)):
                if n == stem + ".wtp":
                    wtp = load(dtt_p)[o:o + s]
            label = os.path.basename(dat_p).split(".")[0] + "_" + stem
            if wta is None or wtp is None:
                print(label, "missing")
                continue
        for i, (off, size, flag, tid) in enumerate(wta_table(wta)):
            d = wtp[off:off + size]
            if d[:4] != b"DDS ":
                print(label, i, "not DDS")
                continue
            w, h, fmt, mips = dds_info(d)
            base = os.path.join(out, "%s_%02d" % (label, i))
            with open(base + ".dds", "wb") as f:
                f.write(d)
            msg = "%s[%d] id=%08x flags=%08x %dx%d %s mips=%d" % (label, i, tid, flag, w, h, fmt, mips)
            if Image is not None:
                try:
                    im = Image.open(io.BytesIO(d))
                    im.load()
                    im.thumbnail((256, 256))
                    im.save(base + ".png")
                    msg += " -> png"
                except Exception as ex:
                    msg += " (no png: %s)" % ex
            print(msg)


if __name__ == "__main__":
    main()
