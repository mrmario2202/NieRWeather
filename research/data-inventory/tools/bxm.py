"""PlatinumGames BXM / binary-XML ('BXM\\0' or 'XML\\0') -> XML text. Read-only.

Header (BE): magic[4], u32 0, u16 nodeCount, u16 dataCount, u32 dataSize
nodes[nodeCount]: u16 childCount, u16 firstChild, u16 attrCount, u16 dataIndex
data[dataCount]:  u16 nameOff, u16 valueOff (0xFFFF = none); strings follow (Shift-JIS/UTF-8).

    python -I bxm.py <file.bxm|gad|sar|seq.bxm> [...]
"""
import struct
import sys
from xml.sax.saxutils import escape, quoteattr


def _dec(b):
    try:
        return b.decode("utf-8")
    except UnicodeDecodeError:
        return b.decode("cp932", "replace")


def parse_bxm(b):
    if b[:4] not in (b"BXM\0", b"XML\0"):
        raise ValueError("not BXM")
    _, n_nodes, n_data, data_size = struct.unpack_from(">IHHI", b, 4)
    p = 16
    nodes = [struct.unpack_from(">HHHH", b, p + 8 * i) for i in range(n_nodes)]
    p += 8 * n_nodes
    data = [struct.unpack_from(">HH", b, p + 4 * i) for i in range(n_data)]
    p += 4 * n_data
    strings = b[p:p + data_size]

    def s(off):
        if off == 0xFFFF:
            return None
        e = strings.index(b"\0", off)
        return _dec(strings[off:e])

    def build(i):
        cc, fc, ac, di = nodes[i]
        name, val = s(data[di][0]), s(data[di][1])
        attrs = [(s(data[di + 1 + k][0]), s(data[di + 1 + k][1])) for k in range(ac)]
        kids = [build(fc + k) for k in range(cc)]
        return (name, val, attrs, kids)

    return build(0)


def to_xml(node, depth=0, out=None):
    out = [] if out is None else out
    name, val, attrs, kids = node
    ind = "  " * depth
    a = "".join(" %s=%s" % (k, quoteattr(v or "")) for k, v in attrs)
    if not kids and val is None:
        out.append("%s<%s%s/>" % (ind, name, a))
    elif not kids:
        out.append("%s<%s%s>%s</%s>" % (ind, name, a, escape(val), name))
    else:
        out.append("%s<%s%s>%s" % (ind, name, a, escape(val) if val else ""))
        for k in kids:
            to_xml(k, depth + 1, out)
        out.append("%s</%s>" % (ind, name))
    return out


if __name__ == "__main__":
    sys.setrecursionlimit(10000)
    sys.stdout.reconfigure(encoding="utf-8")
    for path in sys.argv[1:]:
        print("\n".join(to_xml(parse_bxm(open(path, "rb").read()))))
