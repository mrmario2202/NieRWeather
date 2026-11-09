"""Minimal, self-written readers for NieR:Automata container formats (read-only research use).

CPK (CRI) -> files, DAT/DTT -> files, PAK -> YAX, YAX -> XML, BXM -> XML.
Written from the format descriptions in F-SERVO / NierDocs sources (read, not executed).
Never writes anywhere except the output paths passed in by the caller.
"""
import os
import re
import struct
import zlib
import xml.etree.ElementTree as ET

# ---------------------------------------------------------------- CPK

def _utf_table(buf, base):
    """Parse an @UTF table that starts at buf[base:]. Returns (table_name, rows[list of dict])."""
    if buf[base:base + 4] != b"@UTF":
        raise ValueError("not @UTF at %x" % base)
    (length,) = struct.unpack_from(">I", buf, base + 4)
    t = base + 8  # offsets are relative to here
    _unk, _enc, rows_pos, str_pos, data_pos, name_pos, nfields, row_len, nrows = struct.unpack_from(
        ">BBHIIIHHI", buf, base + 8)

    def rstr(off):
        s = t + str_pos + off
        e = buf.index(b"\0", s)
        return buf[s:e].decode("utf-8", "replace")

    fmt = {0: ">B", 1: ">b", 2: ">H", 3: ">h", 4: ">I", 5: ">i", 6: ">Q", 7: ">q", 8: ">f", 9: ">d"}
    size = {0: 1, 1: 1, 2: 2, 3: 2, 4: 4, 5: 4, 6: 8, 7: 8, 8: 4, 9: 8, 0xA: 4, 0xB: 8, 0xC: 16}

    def read_val(typ, pos):
        if typ in fmt:
            return struct.unpack_from(fmt[typ], buf, pos)[0]
        if typ == 0xA:
            return rstr(struct.unpack_from(">I", buf, pos)[0])
        if typ == 0xB:
            o, l = struct.unpack_from(">II", buf, pos)
            return (t + data_pos + o, l)
        if typ == 0xC:
            return buf[pos:pos + 16]
        raise ValueError("bad type %x" % typ)

    # field descriptors
    p = base + 32
    fields = []
    for _ in range(nfields):
        flags = buf[p]
        p += 1
        name = None
        if flags & 0x10:
            name = rstr(struct.unpack_from(">I", buf, p)[0])
            p += 4
        typ = flags & 0xF
        const = None
        if flags & 0x20:
            const = read_val(typ, p)
            p += size[typ]
        fields.append((name, typ, flags, const))
    rows = []
    for r in range(nrows):
        rp = t + rows_pos + r * row_len
        row = {}
        for name, typ, flags, const in fields:
            if flags & 0x20:
                row[name] = const
            elif flags & 0x40:
                row[name] = read_val(typ, rp)
                rp += size[typ]
            else:
                row[name] = None
        rows.append(row)
    return rstr(name_pos), rows


def crilayla_decompress(src):
    """src = full CRILAYLA blob (starts with b'CRILAYLA')."""
    usize, csize = struct.unpack_from("<II", src, 8)
    comp = src[16:16 + csize]
    header = src[16 + csize:16 + csize + 0x100]
    out = bytearray(usize + 0x100)
    out[0:0x100] = header
    inp = len(comp) - 1
    pool = 0
    left = 0

    def bits(n):
        nonlocal inp, pool, left
        v = 0
        got = 0
        while got < n:
            if left == 0:
                pool = comp[inp]
                left = 8
                inp -= 1
            take = min(left, n - got)
            v = (v << take) | ((pool >> (left - take)) & ((1 << take) - 1))
            left -= take
            got += take
        return v

    out_end = 0x100 + usize - 1
    written = 0
    vle = (2, 3, 5, 8)
    while written < usize:
        if bits(1):
            ref = out_end - written + bits(13) + 3
            ln = 3
            lvl = 0
            while lvl < 4:
                x = bits(vle[lvl])
                ln += x
                if x != (1 << vle[lvl]) - 1:
                    break
                lvl += 1
            if lvl == 4:
                while True:
                    x = bits(8)
                    ln += x
                    if x != 255:
                        break
            for _ in range(ln):
                out[out_end - written] = out[ref]
                ref -= 1
                written += 1
        else:
            out[out_end - written] = bits(8)
            written += 1
    return bytes(out)


class Cpk:
    def __init__(self, path):
        self.path = path
        with open(path, "rb") as f:
            head = f.read(0x800)
            if head[:4] != b"CPK ":
                raise ValueError("not a CPK")
            (hlen,) = struct.unpack_from("<I", head, 8)
            _, hrows = _utf_table(head, 0x10)
            self.header = hrows[0]
            toc_off = self.header["TocOffset"]
            content_off = self.header.get("ContentOffset") or toc_off
            f.seek(toc_off)
            tochead = f.read(16)
            (toclen,) = struct.unpack_from("<I", tochead, 8)
            tocbuf = f.read(toclen)
        _, self.rows = _utf_table(tocbuf, 0)
        self.delta = min(toc_off, content_off)
        self.files = []
        for r in self.rows:
            d = r.get("DirName") or ""
            n = r.get("FileName") or ""
            full = (d + "/" + n) if d else n
            self.files.append((full, r["FileOffset"] + self.delta, r["FileSize"], r["ExtractSize"]))

    def read(self, entry):
        name, off, fsize, esize = entry
        with open(self.path, "rb") as f:
            f.seek(off)
            data = f.read(fsize)
        if fsize != esize and data[:8] == b"CRILAYLA":
            data = crilayla_decompress(data)
        return data

# ---------------------------------------------------------------- DAT / DTT

def dat_files(data):
    if data[:4] != b"DAT\0":
        raise ValueError("not DAT")
    n, off_offs, ext_offs, name_offs, size_offs, hash_offs = struct.unpack_from("<6I", data, 4)
    offs = struct.unpack_from("<%dI" % n, data, off_offs)
    sizes = struct.unpack_from("<%dI" % n, data, size_offs)
    (nl,) = struct.unpack_from("<I", data, name_offs)
    names = []
    for i in range(n):
        s = data[name_offs + 4 + i * nl:name_offs + 4 + (i + 1) * nl]
        names.append(s.split(b"\0")[0].decode("ascii", "replace"))
    return [(names[i], data[offs[i]:offs[i] + sizes[i]]) for i in range(n)]

# ---------------------------------------------------------------- PAK

def pak_files(data):
    (first,) = struct.unpack_from("<I", data, 8)
    count = (first - 4) // 12
    ents = [struct.unpack_from("<3I", data, i * 12) for i in range(count)]
    out = []
    for i, (typ, usize, off) in enumerate(ents):
        end = ents[i + 1][2] if i + 1 < count else len(data)
        size = end - off
        if usize > size:
            (csize,) = struct.unpack_from("<I", data, off)
            blob = zlib.decompress(data[off + 4:off + 4 + csize])
        else:
            blob = data[off:off + usize]
        out.append((typ, blob))
    return out

# ---------------------------------------------------------------- hash names

_HASHES = None


def load_hashes(dart_path):
    """Parse F-SERVO's hashToStringMap.dart as plain data (regex), never executed."""
    global _HASHES
    m = {}
    rx = re.compile(r'^\s*0x([0-9A-Fa-f]+):\s*"((?:[^"\\]|\\.)*)",', re.M)
    with open(dart_path, encoding="utf-8") as f:
        for h, s in rx.findall(f.read()):
            m[int(h, 16)] = s.encode().decode("unicode_escape", "ignore") if "\\" in s else s
    _HASHES = m
    return m


def hname(h):
    if _HASHES and h in _HASHES:
        return _HASHES[h]
    return None

# ---------------------------------------------------------------- YAX -> XML

def yax_to_xml(data):
    (n,) = struct.unpack_from("<I", data, 0)
    nodes = []
    p = 4
    for _ in range(n):
        ind = data[p]
        tag, voff = struct.unpack_from("<II", data, p + 1)
        p += 9
        val = ""
        if voff:
            e = data.index(b"\0", voff)
            val = data[voff:e].decode("shift-jis", "replace")
        nodes.append((ind, tag, val))
    root = ET.Element("root")
    stack = [(-1, root)]
    for ind, tag, val in nodes:
        name = hname(tag)
        if not name or not re.match(r"^[A-Za-z_][\w.\-]*$", name):
            el = ET.Element("UNKNOWN", {"id": hex(tag)})
        else:
            el = ET.Element(name)
        el.text = val
        if val.startswith("0x") and len(val) > 2:
            try:
                s = hname(int(val, 16))
                if s:
                    el.set("str", s)
            except ValueError:
                pass
        while stack[-1][0] >= ind:
            stack.pop()
        stack[-1][1].append(el)
        stack.append((ind, el))
    ET.indent(root, "\t")
    return ET.tostring(root, encoding="unicode")

# ---------------------------------------------------------------- BXM -> XML

def bxm_to_xml(data):
    magic = data[:4]
    if magic not in (b"BXM\0", b"XML\0"):
        raise ValueError("not BXM: %r" % magic)
    _flags, nnodes, ndata, dsize = struct.unpack_from(">IHHI", data, 4)
    node_off = 16
    data_off = node_off + nnodes * 8
    str_off = data_off + ndata * 4

    def s(o):
        if o == 0xFFFF:
            return None
        st = str_off + o
        e = data.index(b"\0", st)
        return data[st:e].decode("shift-jis", "replace")

    nodes = [struct.unpack_from(">HHHH", data, node_off + i * 8) for i in range(nnodes)]
    datas = [struct.unpack_from(">HH", data, data_off + i * 4) for i in range(ndata)]

    def build(i):
        cc, first, ac, di = nodes[i]
        nm, vl = datas[di]
        tag = s(nm) or "node"
        el = ET.Element(tag if re.match(r"^[A-Za-z_][\w.\-]*$", tag) else "node")
        v = s(vl)
        if v:
            el.text = v
        for a in range(ac):
            an, av = datas[di + 1 + a]
            k = s(an) or "attr%d" % a
            if not re.match(r"^[A-Za-z_][\w.\-]*$", k):
                k = "attr%d" % a
            el.set(k, s(av) or "")
        for c in range(cc):
            el.append(build(first + c))
        return el

    root = build(0)
    ET.indent(root, "\t")
    return ET.tostring(root, encoding="unicode")
