"""Minimal CRI CPK writer (CpkMode 1 = TOC with file names + ETOC), uncompressed, Align 2048.

Usage: python -I cpk_write.py <input_dir> <out.cpk>
Every file below <input_dir> is stored under its relative path (forward slashes), e.g.
  <input_dir>/st1/r100.dat  ->  "st1/r100.dat"  (DirName "st1", FileName "r100.dat")

Layout mirrors the game's own CPKs (CPKMC2.49.32): header packet at 0, TOC packet at 0x800, file data from 0x1000
(each file aligned to 2048), ETOC packet at the end. TOC/file CRCs are disabled (EnableTocCrc=0, EnableFileCrc=0)
because CRI's CRC variant was not identified; whether the game requires them is UNTESTED.
Writes only <out.cpk>.
"""
import os
import struct
import sys

ALIGN = 2048
TVERS = "CPKMC2.49.32, DLL3.24.00"

# column storage flags (low nibble = type): 0x10 name, 0x40 per-row value
T_U16, T_U32, T_U64, T_STR, T_DATA = 2, 4, 6, 0xA, 0xB
PER_ROW, ZERO = 0x50, 0x10
_SIZE = {T_U16: 2, T_U32: 4, T_U64: 8, T_STR: 4, T_DATA: 8}
_FMT = {T_U16: ">H", T_U32: ">I", T_U64: ">Q"}


def utf_table(name, columns, rows):
    """columns: list of (col_name, type, storage); rows: list of dicts. Returns @UTF bytes."""
    strings = bytearray(b"<NULL>\0")
    str_index = {"<NULL>": 0}

    def s(v):
        if v not in str_index:
            str_index[v] = len(strings)
            strings.extend(v.encode("utf-8") + b"\0")
        return str_index[v]

    name_off = s(name)
    desc = bytearray()
    for cname, typ, storage in columns:
        desc += bytes([storage | typ]) + struct.pack(">I", s(cname))
    row_len = sum(_SIZE[t] for _, t, st in columns if st == PER_ROW)
    rows_bin = bytearray()
    for r in rows:
        for cname, typ, storage in columns:
            if storage != PER_ROW:
                continue
            v = r.get(cname)
            if typ == T_STR:
                rows_bin += struct.pack(">I", s(v) if v else 0)
            elif typ == T_DATA:
                rows_bin += struct.pack(">II", 0, 0)
            else:
                rows_bin += struct.pack(_FMT[typ], v or 0)
    rows_pos = 24 + len(desc)               # relative to table start + 8
    str_pos = rows_pos + len(rows_bin)
    data_pos = str_pos + len(strings)
    body = struct.pack(">BBHIIIHHI", 0, 0, rows_pos, str_pos, data_pos, name_off,
                       len(columns), row_len, len(rows))
    body += desc + rows_bin + strings
    while len(body) % 8:
        body += b"\0"
    return b"@UTF" + struct.pack(">I", len(body)) + body


def packet(tag, utf):
    return tag + b"\xff\0\0\0" + struct.pack("<II", len(utf), 0) + utf


def align(n, a=ALIGN):
    return (n + a - 1) // a * a


HEADER_COLS = [
    ("UpdateDateTime", T_U64, PER_ROW), ("FileSize", T_U64, ZERO), ("ContentOffset", T_U64, PER_ROW),
    ("ContentSize", T_U64, PER_ROW), ("TocOffset", T_U64, PER_ROW), ("TocSize", T_U64, PER_ROW),
    ("TocCrc", T_U32, PER_ROW), ("HtocOffset", T_U64, ZERO), ("HtocSize", T_U64, ZERO),
    ("EtocOffset", T_U64, PER_ROW), ("EtocSize", T_U64, PER_ROW), ("ItocOffset", T_U64, ZERO),
    ("ItocSize", T_U64, ZERO), ("ItocCrc", T_U32, ZERO), ("GtocOffset", T_U64, ZERO), ("GtocSize", T_U64, ZERO),
    ("GtocCrc", T_U32, ZERO), ("HgtocOffset", T_U64, ZERO), ("HgtocSize", T_U64, ZERO),
    ("EnabledPackedSize", T_U64, PER_ROW), ("EnabledDataSize", T_U64, PER_ROW), ("TotalDataSize", T_U64, ZERO),
    ("Tocs", T_U32, ZERO), ("Files", T_U32, PER_ROW), ("Groups", T_U32, PER_ROW), ("Attrs", T_U32, PER_ROW),
    ("TotalFiles", T_U32, ZERO), ("Directories", T_U32, ZERO), ("Updates", T_U32, ZERO),
    ("Version", T_U16, PER_ROW), ("Revision", T_U16, PER_ROW), ("Align", T_U16, PER_ROW),
    ("Sorted", T_U16, PER_ROW), ("EnableFileName", T_U16, PER_ROW), ("EID", T_U16, ZERO),
    ("CpkMode", T_U32, PER_ROW), ("Tvers", T_STR, PER_ROW), ("Comment", T_STR, ZERO), ("Codec", T_U32, PER_ROW),
    ("DpkItoc", T_U32, PER_ROW), ("EnableTocCrc", T_U16, PER_ROW), ("EnableFileCrc", T_U16, PER_ROW),
    ("CrcMode", T_U32, PER_ROW), ("CrcTable", T_DATA, PER_ROW),
]
TOC_COLS = [
    ("DirName", T_STR, PER_ROW), ("FileName", T_STR, PER_ROW), ("FileSize", T_U32, PER_ROW),
    ("ExtractSize", T_U32, PER_ROW), ("FileOffset", T_U64, PER_ROW), ("ID", T_U32, PER_ROW),
    ("UserString", T_STR, ZERO), ("CRC", T_U32, PER_ROW),
]
ETOC_COLS = [("UpdateDateTime", T_U64, PER_ROW), ("LocalDir", T_STR, PER_ROW)]


def build(in_dir, out_path):
    entries = []
    for root, _dirs, files in os.walk(in_dir):
        for f in files:
            full = os.path.join(root, f)
            rel = os.path.relpath(full, in_dir).replace(os.sep, "/")
            entries.append((rel, full))
    entries.sort(key=lambda e: e[0])          # Sorted = 1
    if not entries:
        raise SystemExit("no files in " + in_dir)
    sizes = [os.path.getsize(f) for _, f in entries]

    toc_off = ALIGN
    # TOC size does not depend on offsets values (fixed-width rows), so build once with dummy offsets
    def toc_rows(offsets):
        rows = []
        for i, ((rel, _), sz) in enumerate(zip(entries, sizes)):
            d, _, n = rel.rpartition("/")
            rows.append({"DirName": d, "FileName": n, "FileSize": sz, "ExtractSize": sz,
                         "FileOffset": offsets[i] - toc_off, "ID": i, "CRC": 0})
        return rows

    toc_len = len(packet(b"TOC ", utf_table("CpkTocInfoEx", TOC_COLS, toc_rows([toc_off] * len(entries)))))
    content_off = align(toc_off + toc_len)
    offsets, pos = [], content_off
    for sz in sizes:
        offsets.append(pos)
        pos = align(pos + sz)
    etoc_off = pos
    toc_pkt = packet(b"TOC ", utf_table("CpkTocInfoEx", TOC_COLS, toc_rows(offsets)))
    assert len(toc_pkt) == toc_len
    dirs = sorted({rel.rpartition("/")[0] for rel, _ in entries})
    etoc_pkt = packet(b"ETOC", utf_table("CpkEtocInfo", ETOC_COLS,
                                          [{"UpdateDateTime": 0, "LocalDir": d} for d in dirs] +
                                          [{"UpdateDateTime": 0, "LocalDir": ""}]))
    total = sum(sizes)
    hdr = {"UpdateDateTime": 1, "ContentOffset": content_off, "ContentSize": etoc_off - content_off,
           "TocOffset": toc_off, "TocSize": len(toc_pkt), "TocCrc": 0, "EtocOffset": etoc_off,
           "EtocSize": len(etoc_pkt), "EnabledPackedSize": total, "EnabledDataSize": total,
           "Files": len(entries), "Groups": 0, "Attrs": 0, "Version": 7, "Revision": 14, "Align": ALIGN,
           "Sorted": 1, "EnableFileName": 1, "CpkMode": 1, "Tvers": TVERS, "Codec": 0, "DpkItoc": 0,
           "EnableTocCrc": 0, "EnableFileCrc": 0, "CrcMode": 0}
    hdr_pkt = packet(b"CPK ", utf_table("CpkHeader", HEADER_COLS, [hdr]))
    assert len(hdr_pkt) <= ALIGN - 6
    with open(out_path, "wb") as o:
        o.write(hdr_pkt)
        o.write(b"\0" * (ALIGN - 6 - len(hdr_pkt)) + b"(c)CRI")
        o.write(toc_pkt)
        o.write(b"\0" * (content_off - toc_off - len(toc_pkt)))
        for (rel, full), off, sz in zip(entries, offsets, sizes):
            assert o.tell() == off
            with open(full, "rb") as f:
                o.write(f.read())
            o.write(b"\0" * (align(off + sz) - off - sz))
        assert o.tell() == etoc_off
        o.write(etoc_pkt)
    print("wrote", out_path, len(entries), "files")


if __name__ == "__main__":
    build(sys.argv[1], sys.argv[2])
