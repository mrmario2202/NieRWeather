"""Read-only CRI CPK TOC lister (own implementation, no third-party code).
Usage: python -I cpk_list.py <out.tsv> <cpk> [<cpk> ...]
Writes: cpk\tdir\tname\tsize\textract\toffset
"""
import struct
import sys


def decrypt(buf):
    m, t = 0x655F, 0x4115
    out = bytearray(len(buf))
    for i, b in enumerate(buf):
        out[i] = b ^ (m & 0xFF)
        m = (m * t) & 0xFFFFFFFF
    return bytes(out)


def parse_utf(buf):
    if buf[:4] != b"@UTF":
        buf = decrypt(buf)
        if buf[:4] != b"@UTF":
            raise ValueError("not @UTF")
    size = struct.unpack_from(">I", buf, 4)[0]
    t = buf[8:8 + size]
    _unk, rows_off, str_off, data_off, name_off, ncol, rowlen, nrows = struct.unpack_from(">HHIIIHHI", t, 0)

    def cstr(o):
        e = t.index(b"\0", str_off + o)
        return t[str_off + o:e].decode("utf-8", "replace")

    fmt = {0: ">B", 1: ">b", 2: ">H", 3: ">h", 4: ">I", 5: ">i", 6: ">Q", 7: ">q", 8: ">f", 9: ">d"}

    def read_val(typ, off):
        if typ in fmt:
            return struct.unpack_from(fmt[typ], t, off)[0], struct.calcsize(fmt[typ])
        if typ == 0xA:
            return cstr(struct.unpack_from(">I", t, off)[0]), 4
        if typ == 0xB:
            o, l = struct.unpack_from(">II", t, off)
            return (data_off + o, l), 8
        raise ValueError("type %x" % typ)

    cols = []
    p = 24
    for _ in range(ncol):
        flags = t[p]
        name = cstr(struct.unpack_from(">I", t, p + 1)[0])
        p += 5
        storage, typ = flags & 0xF0, flags & 0x0F
        const = None
        if storage == 0x30:
            const, n = read_val(typ, p)
            p += n
        cols.append((name, storage, typ, const))
    rows = []
    for r in range(nrows):
        p = rows_off + r * rowlen
        row = {}
        for name, storage, typ, const in cols:
            if storage == 0x50:
                v, n = read_val(typ, p)
                p += n
                row[name] = v
            elif storage == 0x30:
                row[name] = const
            else:
                row[name] = None
        rows.append(row)
    return rows


def list_cpk(path):
    with open(path, "rb") as f:
        hdr = f.read(0x800)
        assert hdr[:4] == b"CPK ", path
        utf_size = struct.unpack_from("<Q", hdr, 8)[0]
        f.seek(0x10)
        header = parse_utf(f.read(utf_size))[0]
        toc_off = header.get("TocOffset")
        content_off = header.get("ContentOffset") or 0
        if not toc_off:
            return []
        f.seek(toc_off)
        th = f.read(16)
        assert th[:4] == b"TOC ", th
        tsize = struct.unpack_from("<Q", th, 8)[0]
        rows = parse_utf(f.read(tsize))
        base = min(toc_off, content_off) if content_off else toc_off
        out = []
        for r in rows:
            out.append((r.get("DirName") or "", r.get("FileName") or "", r.get("FileSize"), r.get("ExtractSize"),
                        (r.get("FileOffset") or 0) + base))
        return out


def main():
    outp = sys.argv[1]
    with open(outp, "w", encoding="utf-8") as o:
        for p in sys.argv[2:]:
            try:
                for d, n, s, e, off in list_cpk(p):
                    o.write("%s\t%s\t%s\t%s\t%s\t%s\n" % (p.split("\\")[-1].split("/")[-1], d, n, s, e, off))
            except Exception as ex:  # noqa
                print("FAILED", p, ex)


if __name__ == "__main__":
    main()
