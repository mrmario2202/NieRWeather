"""Minimal read-only PE inspector: lists imported DLLs/functions and greps ASCII/UTF-16 strings.
Usage: python -I pe_scan.py <exe> [regex ...]
"""
import re
import struct
import sys


def rva_to_off(sections, rva):
    for va, vsz, raw, rsz in sections:
        if va <= rva < va + max(vsz, rsz):
            return rva - va + raw
    return None


def read_cstr(data, off):
    end = data.index(b"\0", off)
    return data[off:end].decode("latin-1")


def imports(data):
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    assert data[pe:pe + 4] == b"PE\0\0"
    nsec = struct.unpack_from("<H", data, pe + 6)[0]
    optsz = struct.unpack_from("<H", data, pe + 20)[0]
    opt = pe + 24
    magic = struct.unpack_from("<H", data, opt)[0]
    ddir = opt + (112 if magic == 0x20B else 96)
    imp_rva, _ = struct.unpack_from("<II", data, ddir + 8)
    dimp_rva, _ = struct.unpack_from("<II", data, ddir + 13 * 8)
    sec = opt + optsz
    sections = []
    for i in range(nsec):
        name, vsz, va, rsz, raw = struct.unpack_from("<8sIIII", data, sec + i * 40)
        sections.append((va, vsz, raw, rsz))
    out = {}
    off = rva_to_off(sections, imp_rva)
    while off is not None:
        oft, _, _, name_rva, ft = struct.unpack_from("<IIIII", data, off)
        if name_rva == 0:
            break
        dll = read_cstr(data, rva_to_off(sections, name_rva))
        funcs = []
        t = rva_to_off(sections, oft or ft)
        while t is not None:
            v = struct.unpack_from("<Q" if magic == 0x20B else "<I", data, t)[0]
            if v == 0:
                break
            if v >> 63 if magic == 0x20B else v >> 31:
                funcs.append("#%d" % (v & 0xFFFF))
            else:
                funcs.append(read_cstr(data, rva_to_off(sections, v & 0x7FFFFFFF) + 2))
            t += 8 if magic == 0x20B else 4
        out[dll] = funcs
        off += 20
    delayed = []
    off = rva_to_off(sections, dimp_rva) if dimp_rva else None
    while off is not None:
        attrs, name_rva = struct.unpack_from("<II", data, off)
        if name_rva == 0:
            break
        delayed.append(read_cstr(data, rva_to_off(sections, name_rva)))
        off += 32
    return out, delayed


def main():
    path = sys.argv[1]
    pats = [re.compile(p.encode(), re.I) for p in sys.argv[2:]]
    data = open(path, "rb").read()
    try:
        imp, delayed = imports(data)
        for dll, funcs in imp.items():
            print("IMPORT", dll, len(funcs))
            if re.search(r"audio|wasapi|mmdev|dsound|winmm|ole32|avrt|xinput|steam", dll, re.I):
                print("   ", ", ".join(funcs[:80]))
        print("DELAYLOAD", delayed)
    except Exception as e:  # noqa
        print("import parse failed:", e)
    if not pats:
        return
    seen = set()
    for m in re.finditer(rb"[\x20-\x7e]{5,}", data):
        s = m.group()
        if any(p.search(s) for p in pats) and s not in seen:
            seen.add(s)
            print("A 0x%08x %s" % (m.start(), s.decode()))
    for m in re.finditer(rb"(?:[\x20-\x7e]\x00){5,}", data):
        s = m.group().decode("utf-16le")
        if any(p.search(s.encode()) for p in pats) and s not in seen:
            seen.add(s)
            print("W 0x%08x %s" % (m.start(), s))


if __name__ == "__main__":
    main()
