"""Dump sound/BGM area (.sar) entries from every wd*/g*.dat and st*/r*.dat in the CPKs. Read-only.

For each .sar: the <Name>, InEvent/OutEvent (Wwise event names), and the first Point/Origin.
usage: python -I sar_names.py <game_data_dir> <cpk_files.tsv> <out.tsv>
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from cpk import CPK  # noqa: E402
from dat import parse_dat  # noqa: E402
from bxm import parse_bxm  # noqa: E402

sys.setrecursionlimit(10000)


def walk(node, path=()):
    name, val, attrs, kids = node
    yield path + (name,), val, attrs
    for k in kids:
        yield from walk(k, path + (name,))


def records(tree):
    """Yield one dict per <Layer>/<ShapeGroup>: layer Name, Field Type, InEvent/OutEvent, first point."""
    ftype = dict(tree[2]).get("Type", "")
    for layer in tree[3]:
        if layer[0] != "Layer":
            continue
        la = dict(layer[2])
        groups = [g for g in layer[3] if g[0] == "ShapeGroup"] or [None]
        for g in groups:
            d = {"Name": la.get("Name", ""), "Type": ftype, "Layer": la.get("IsEnable", "")}
            if g is not None:
                ga = dict(g[2])
                d["InEvent"], d["OutEvent"] = ga.get("InEvent", ""), ga.get("OutEvent", "")
                xs = []
                for path, v, a in walk(g):
                    pos = dict(a).get("Pos")
                    if pos:
                        try:
                            x, y, z = (float(t) for t in pos.split()[:3])
                        except ValueError:
                            continue
                        if x or y or z:
                            xs.append((x, y, z))
                if xs:
                    n = len(xs)
                    d["pos"] = "%.1f %.1f %.1f (n=%d)" % (sum(p[0] for p in xs) / n, sum(p[1] for p in xs) / n,
                                                         sum(p[2] for p in xs) / n, n)
            yield d


def main():
    data_dir, tsv, out = sys.argv[1:4]
    want = {}
    for line in open(tsv, encoding="utf-8").read().splitlines()[1:]:
        cpk, path = line.split("\t")[:2]
        if re.match(r"(wd[0-9a]/g\w+|st\d/r\w+)\.dat$", path):
            want.setdefault(cpk, []).append(path)
    with open(out, "w", encoding="utf-8") as o:
        o.write("container\tsar\tname\tType\tLayer\tInEvent\tOutEvent\tpos\n")
        for cpk, paths in sorted(want.items()):
            c = CPK(os.path.join(data_dir, cpk))
            ents = {e.path: e for e in c.files}
            for p in paths:
                b = c.read(ents[p])
                try:
                    items = parse_dat(b)
                except ValueError:
                    continue
                for n, off, size in items:
                    if not n.endswith(".sar"):
                        continue
                    try:
                        tree = parse_bxm(b[off:off + size])
                    except Exception as ex:
                        o.write("%s\t%s\t!ERR %r\t\t\t\t\t\n" % (p, n, ex))
                        continue
                    for d in records(tree):
                        o.write("%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n" % (
                            p, n, d.get("Name", ""), d.get("Type", ""), d.get("Layer", ""),
                            d.get("InEvent", ""), d.get("OutEvent", ""), d.get("pos", "")))


if __name__ == "__main__":
    main()
