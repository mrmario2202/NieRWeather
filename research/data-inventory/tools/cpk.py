"""Pure-Python CRI CPK reader (read-only): @UTF tables, TOC/ITOC/ETOC, CRILAYLA.

Written for NieR:Automata data*.cpk but generic. No dependencies.

    python -I cpk.py list <file.cpk> [--tsv]
    python -I cpk.py extract <file.cpk> <outdir> <pattern> [<pattern> ...]   (fnmatch on dir/name, case-insensitive)
    python -I cpk.py header <file.cpk>

Library:
    c = CPK(path); for e in c.files: ...; data = c.read(e)
"""
import fnmatch
import os
import struct
import sys

# ---------------------------------------------------------------- @UTF
_TYPES = {
    0x0: (">B", 1), 0x1: (">b", 1), 0x2: (">H", 2), 0x3: (">h", 2),
    0x4: (">I", 4), 0x5: (">i", 4), 0x6: (">Q", 8), 0x7: (">q", 8),
    0x8: (">f", 4), 0x9: (">d", 8),
}
STORAGE_ZERO, STORAGE_CONST, STORAGE_ROW, STORAGE_CONST2 = 0x10, 0x30, 0x50, 0x70


def utf_decrypt(b):
    """CRI @UTF XOR 'encryption' (used when the table does not start with @UTF)."""
    out = bytearray(len(b))
    m, t = 0x655F, 0x4115
    for i, c in enumerate(b):
        out[i] = c ^ (m & 0xFF)
        m = (m * t) & 0xFFFFFFFF
    return bytes(out)


class UTF:
    def __init__(self, b):
        if b[:4] != b"@UTF":
            d = utf_decrypt(b)
            if d[:4] != b"@UTF":
                raise ValueError("not an @UTF table")
            b = d
        self.raw = b
        (size,) = struct.unpack_from(">I", b, 4)
        base = 8
        ver, rows_off, str_off, data_off, name_off, ncols, rowlen, nrows = struct.unpack_from(
            ">HHIIIHHI", b, 8)
        self.rows_off = rows_off + base
        self.str_off = str_off + base
        self.data_off = data_off + base
        self.name = self._str(name_off)
        self.columns = []
        p = 0x20
        for _ in range(ncols):
            flags = b[p]
            p += 1
            (noff,) = struct.unpack_from(">I", b, p)
            p += 4
            st, ty = flags & 0xF0, flags & 0x0F
            col = {"name": self._str(noff), "storage": st, "type": ty, "const": None}
            if st in (STORAGE_CONST, STORAGE_CONST2):
                col["const"], n = self._val(ty, p)
                p += n
            self.columns.append(col)
        self.rows = []
        for r in range(nrows):
            p = self.rows_off + r * rowlen
            row = {}
            for col in self.columns:
                st = col["storage"]
                if st == STORAGE_ZERO:
                    row[col["name"]] = None
                elif st in (STORAGE_CONST, STORAGE_CONST2):
                    row[col["name"]] = col["const"]
                elif st == STORAGE_ROW:
                    v, n = self._val(col["type"], p)
                    row[col["name"]] = v
                    p += n
                else:
                    raise ValueError("storage %x" % st)
            self.rows.append(row)

    def _str(self, off):
        b = self.raw
        s = self.str_off + off
        e = b.index(b"\0", s)
        raw = b[s:e]
        try:
            return raw.decode("utf-8")
        except UnicodeDecodeError:
            return raw.decode("cp932", "replace")

    def _val(self, ty, p):
        b = self.raw
        if ty in _TYPES:
            fmt, n = _TYPES[ty]
            return struct.unpack_from(fmt, b, p)[0], n
        if ty == 0xA:
            (o,) = struct.unpack_from(">I", b, p)
            return self._str(o), 4
        if ty == 0xB:
            o, n = struct.unpack_from(">II", b, p)
            s = self.data_off + o
            return b[s:s + n], 8
        raise ValueError("type %x" % ty)


# ---------------------------------------------------------------- CRILAYLA
def crilayla_decompress(src):
    """Decompress a CRILAYLA blob (bit stream read backwards, 0x100 raw header prefix)."""
    if src[:8] != b"CRILAYLA":
        return src
    usize, hoff = struct.unpack_from("<II", src, 8)
    out = bytearray(usize + 0x100)
    out[0:0x100] = src[hoff + 0x10:hoff + 0x10 + 0x100]
    pos = hoff + 0x10 - 1          # input read backwards from here
    out_end = 0x100 + usize - 1
    written = 0
    pool = 0
    left = 0
    vle = (2, 3, 5, 8)

    def bits(n):
        nonlocal pool, left, pos
        r = 0
        while n:
            if left == 0:
                pool = src[pos]
                left = 8
                pos -= 1
            take = n if n < left else left
            r = (r << take) | ((pool >> (left - take)) & ((1 << take) - 1))
            left -= take
            n -= take
        return r

    while written < usize:
        if bits(1):
            ref = out_end - written + bits(13) + 3
            length = 3
            maxed = True
            for lv in vle:
                v = bits(lv)
                length += v
                if v != (1 << lv) - 1:
                    maxed = False
                    break
            if maxed:
                while True:
                    v = bits(8)
                    length += v
                    if v != 255:
                        break
            for _ in range(length):
                out[out_end - written] = out[ref]
                ref -= 1
                written += 1
        else:
            out[out_end - written] = bits(8)
            written += 1
    return bytes(out)


_native = None
try:
    import ctypes
    _dll_path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "native", "crilayla.dll")
    if os.path.exists(_dll_path):
        _native = ctypes.CDLL(_dll_path)
        _native.crilayla_decompress.restype = ctypes.c_int64
        _native.crilayla_decompress.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_size_t]
except OSError:
    _native = None


def decompress(src):
    """CRILAYLA decompress using native helper if built, else pure Python."""
    if src[:8] != b"CRILAYLA":
        return src
    if _native is not None:
        usize = struct.unpack_from("<I", src, 8)[0]
        buf = ctypes.create_string_buffer(usize + 0x100)
        n = _native.crilayla_decompress(src, len(src), buf, usize + 0x100)
        if n < 0:
            raise ValueError("CRILAYLA native error %d" % n)
        return buf.raw[:n]
    return crilayla_decompress(src)


# ---------------------------------------------------------------- CPK
class Entry:
    __slots__ = ("dir", "name", "size", "extract_size", "offset", "id", "user", "cpk")

    @property
    def path(self):
        return (self.dir + "/" + self.name) if self.dir else self.name

    @property
    def compressed(self):
        return self.extract_size is not None and self.extract_size != self.size


class CPK:
    def __init__(self, path):
        self.path = path
        self.f = open(path, "rb")
        hdr = self.f.read(16)
        if hdr[:4] != b"CPK ":
            raise ValueError("not a CPK: %r" % hdr[:4])
        (utf_size,) = struct.unpack_from("<Q", hdr, 8)
        self.header = UTF(self.f.read(utf_size)).rows[0]
        self.files = []
        h = self.header
        toc_off, content_off = h.get("TocOffset"), h.get("ContentOffset")
        if toc_off:
            self._read_toc(toc_off, content_off)
        elif h.get("ItocOffset"):
            self._read_itoc(h["ItocOffset"], content_off)

    def _table(self, off, magic):
        self.f.seek(off)
        b = self.f.read(16)
        if b[:4] != magic:
            raise ValueError("expected %r at %x" % (magic, off))
        (n,) = struct.unpack_from("<Q", b, 8)
        return UTF(self.f.read(n))

    def _read_toc(self, toc_off, content_off):
        t = self._table(toc_off, b"TOC ")
        if content_off is None or content_off < 0:
            add = toc_off
        elif toc_off < 0:
            add = content_off
        else:
            add = min(content_off, toc_off)
        for r in t.rows:
            e = Entry()
            e.cpk = self
            e.dir = r.get("DirName") or ""
            e.name = r.get("FileName") or ""
            e.size = r.get("FileSize")
            e.extract_size = r.get("ExtractSize")
            e.offset = r.get("FileOffset") + add
            e.id = r.get("ID")
            e.user = r.get("UserString")
            self.files.append(e)

    def _read_itoc(self, itoc_off, content_off):
        t = self._table(itoc_off, b"ITOC")
        r0 = t.rows[0]
        items = []
        for key in ("DataL", "DataH"):
            blob = r0.get(key)
            if blob:
                items += UTF(blob).rows
        items.sort(key=lambda r: r["ID"])
        align = self.header.get("Align") or 1
        off = content_off
        for r in items:
            e = Entry()
            e.cpk = self
            e.dir = ""
            e.id = r["ID"]
            e.name = "%05d" % r["ID"]
            e.size = r["FileSize"]
            e.extract_size = r.get("ExtractSize", e.size)
            e.offset = off
            e.user = None
            off += e.size
            if off % align:
                off += align - off % align
            self.files.append(e)

    def read_raw(self, e):
        self.f.seek(e.offset)
        return self.f.read(e.size)

    def read(self, e):
        b = self.read_raw(e)
        if b[:8] == b"CRILAYLA":
            b = decompress(b)
        return b


def _safe_join(root, rel):
    rel = rel.replace("\\", "/").lstrip("/")
    p = os.path.normpath(os.path.join(root, rel))
    if not os.path.abspath(p).startswith(os.path.abspath(root)):
        raise ValueError("path escape: " + rel)
    return p


def main(argv):
    sys.stdout.reconfigure(encoding="utf-8")
    cmd = argv[1]
    if cmd == "header":
        c = CPK(argv[2])
        for k, v in c.header.items():
            print(k, v if not isinstance(v, bytes) else "<%d bytes>" % len(v))
    elif cmd == "list":
        c = CPK(argv[2])
        for e in c.files:
            print("%s\t%d\t%s\t%d" % (e.path, e.size, e.extract_size, e.offset))
    elif cmd == "extract":
        c = CPK(argv[2])
        out = argv[3]
        pats = [p.lower() for p in argv[4:]]
        for e in c.files:
            if any(fnmatch.fnmatch(e.path.lower(), p) for p in pats):
                dst = _safe_join(out, e.path)
                os.makedirs(os.path.dirname(dst), exist_ok=True)
                data = c.read(e)
                with open(dst, "wb") as f:
                    f.write(data)
                print("extracted %s (%d -> %d)" % (e.path, e.size, len(data)))


if __name__ == "__main__":
    main(sys.argv)
