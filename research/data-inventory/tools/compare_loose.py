"""Compare loose data/<dir>/*.dat|dtt files against their CPK originals, per DAT sub-file.

usage: python -I compare_loose.py <game_data_dir> <cpk_files.tsv> [subdir ...]
Output TSV: loose_path, cpk, loose_size, cpk_size, verdict, differing sub-files
"""
import hashlib
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from cpk import CPK  # noqa: E402
from dat import parse_dat  # noqa: E402


def h(b):
    return hashlib.sha1(b).hexdigest()


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    data_dir, tsv = sys.argv[1], sys.argv[2]
    subdirs = sys.argv[3:] or ["ba", "bg", "wd1", "wd3", "wd5"]
    index = {}
    for line in open(tsv, encoding="utf-8").read().splitlines()[1:]:
        cpk, path, size, xsize, off = line.split("\t")
        index.setdefault(path.lower(), []).append(cpk)
    cpks = {}
    print("loose\tcpk\tloose_size\tcpk_size\tverdict\tdetail")
    for sd in subdirs:
        d = os.path.join(data_dir, sd)
        for fn in sorted(os.listdir(d)):
            rel = (sd + "/" + fn).lower()
            loose = open(os.path.join(d, fn), "rb").read()
            hits = index.get(rel)
            if not hits:
                print("%s\t-\t%d\t-\tNOT_IN_ANY_CPK\t" % (rel, len(loose)))
                continue
            cname = hits[-1]  # later/higher-numbered cpk wins if duplicated
            if cname not in cpks:
                cpks[cname] = CPK(os.path.join(data_dir, cname))
            c = cpks[cname]
            ent = [e for e in c.files if e.path.lower() == rel][0]
            orig = c.read(ent)
            if orig == loose:
                print("%s\t%s\t%d\t%d\tIDENTICAL\t" % (rel, cname, len(loose), len(orig)))
                continue
            detail = ""
            if loose[:4] == b"DAT\0" and orig[:4] == b"DAT\0":
                a = {n: h(loose[o:o + s]) for n, o, s in parse_dat(loose)}
                bb = {n: h(orig[o:o + s]) for n, o, s in parse_dat(orig)}
                changed = sorted(n for n in a if n in bb and a[n] != bb[n])
                added = sorted(set(a) - set(bb))
                removed = sorted(set(bb) - set(a))
                detail = "changed=%s added=%s removed=%s" % (",".join(changed), ",".join(added), ",".join(removed))
            print("%s\t%s\t%d\t%d\tDIFFERENT\t%s\t(all cpks: %s)" % (rel, cname, len(loose), len(orig), detail, ",".join(hits)))


if __name__ == "__main__":
    main()
