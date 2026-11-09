"""Extract CPK entries matching patterns, unpack DAT/DTT/EFF containers into <name>_<ext>/ folders,
and convert BXM/XML-binary sub-files to .xml next to them. Read-only on the game folder.

usage: python -I extract_tree.py <game_data_dir> <cpk_files.tsv> <outdir> <pattern> [...]
pattern is fnmatch on the in-CPK path, e.g. 'st1/*.dat' 'effect/*.eff'
"""
import fnmatch
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from cpk import CPK  # noqa: E402
from dat import parse_dat  # noqa: E402
from bxm import parse_bxm, to_xml  # noqa: E402

sys.setrecursionlimit(10000)


def safe(name):
    return "".join(ch if ch.isalnum() or ch in "._-" else "_" for ch in name)


def unpack(blob, folder, depth=0, convert=True):
    os.makedirs(folder, exist_ok=True)
    for name, off, size in parse_dat(blob):
        sub = blob[off:off + size]
        p = os.path.join(folder, safe(name))
        with open(p, "wb") as f:
            f.write(sub)
        if convert and sub[:4] in (b"BXM\0", b"XML\0"):
            try:
                with open(p + ".xml", "w", encoding="utf-8") as f:
                    f.write("\n".join(to_xml(parse_bxm(sub))))
            except Exception as ex:
                print("bxm fail", p, ex)
        if depth < 2 and sub[:4] == b"DAT\0":
            unpack(sub, p.replace(".", "_") + "_", depth + 1, convert)


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    data_dir, tsv, out = sys.argv[1], sys.argv[2], sys.argv[3]
    pats = [x.lower() for x in sys.argv[4:]]
    wanted = {}
    for line in open(tsv, encoding="utf-8").read().splitlines()[1:]:
        cpk, path = line.split("\t")[:2]
        if any(fnmatch.fnmatch(path.lower(), p) for p in pats):
            wanted.setdefault(cpk, []).append(path)
    for cpk, paths in wanted.items():
        c = CPK(os.path.join(data_dir, cpk))
        ents = {e.path: e for e in c.files}
        for path in paths:
            b = c.read(ents[path])
            folder = os.path.join(out, *[safe(x) for x in path.split("/")])
            if b[:4] == b"DAT\0":
                unpack(b, folder.replace(".", "_"))
            else:
                os.makedirs(os.path.dirname(folder), exist_ok=True)
                with open(folder, "wb") as f:
                    f.write(b)
                if b[:4] in (b"BXM\0", b"XML\0"):
                    with open(folder + ".xml", "w", encoding="utf-8") as f:
                        f.write("\n".join(to_xml(parse_bxm(b))))
            print("ok", cpk, path, len(b))


if __name__ == "__main__":
    main()
