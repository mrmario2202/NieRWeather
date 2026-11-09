"""List every DAT/DTT/EFF/EVN sub-file inside every data*.cpk (and loose data/ files). Read-only.

usage: python -I deep_inventory.py <game_data_dir> <out.tsv>
Columns: source, container, inner, size, magic
Nested DATs (e.g. effect DATs inside a .dat) are expanded one more level as container>inner.
"""
import glob
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from cpk import CPK  # noqa: E402
from dat import parse_dat  # noqa: E402


def magic_str(b):
    m = b[:4]
    if all(32 <= c < 127 or c == 0 for c in m) and any(c for c in m):
        return m.replace(b"\0", b".").decode("ascii")
    return m.hex()


def dat_header_partial(f, base, size):
    """Read DAT tables of an uncompressed entry without reading the whole file."""
    f.seek(base)
    h = f.read(32)
    if h[:4] != b"DAT\0":
        return None, h
    n, o_off, o_ext, o_name, o_size, o_hash, _ = struct.unpack_from("<7I", h, 4)
    end = max(o_off, o_ext, o_size) + 4 * n + 16
    f.seek(base + o_name)
    nlen = struct.unpack("<I", f.read(4))[0]
    end = max(end, o_name + 4 + n * nlen + 16)
    f.seek(base)
    return f.read(min(end, size)), h


def rows_for_blob(src, container, b, depth=0):
    out = []
    try:
        entries = parse_dat(b)
    except Exception:
        return out
    for name, off, size in entries:
        sub = b[off:off + size]
        out.append((src, container, name, size, magic_str(sub)))
        if depth == 0 and sub[:4] == b"DAT\0":
            out += rows_for_blob(src, container + ">" + name, sub, 1)
    return out


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    data_dir, out_path = sys.argv[1], sys.argv[2]
    with open(out_path, "w", encoding="utf-8") as out:
        out.write("source\tcontainer\tinner\tsize\tmagic\n")
        for cp in sorted(glob.glob(os.path.join(data_dir, "data*.cpk"))):
            c = CPK(cp)
            src = os.path.basename(cp)
            for e in c.files:
                ext = e.name.rsplit(".", 1)[-1].lower()
                if ext not in ("dat", "dtt", "eff", "evn", "pak"):
                    continue
                try:
                    if e.compressed:
                        b = c.read(e)
                        rows = rows_for_blob(src, e.path, b)
                    else:
                        part, h = dat_header_partial(c.f, e.offset, e.size)
                        if part is None:
                            continue
                        rows = []
                        for name, off, size in parse_dat(part):
                            c.f.seek(e.offset + off)
                            sub = c.f.read(4 if size >= 4 else size)
                            rows.append((src, e.path, name, size, magic_str(sub)))
                except Exception as ex:  # keep going, record failure
                    rows = [(src, e.path, "!ERROR " + repr(ex), 0, "")]
                for r in rows:
                    out.write("%s\t%s\t%s\t%d\t%s\n" % r)
        for sd in ("ba", "bg", "wd1", "wd3", "wd5"):
            for p in sorted(glob.glob(os.path.join(data_dir, sd, "*"))):
                b = open(p, "rb").read()
                for r in rows_for_blob("LOOSE", sd + "/" + os.path.basename(p), b):
                    out.write("%s\t%s\t%s\t%d\t%s\n" % r)


if __name__ == "__main__":
    main()
