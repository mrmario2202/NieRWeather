"""Collect Wwise event IDs from every .bnk (inside CPK DATs and loose data/sound) and test candidate
event names against them via the Wwise FNV-1 32-bit hash of the lower-cased name. Read-only.

usage: python -I wwise_events.py <game_data_dir> <cpk_files.tsv> <out_events.tsv> [names.txt ...]
names.txt: one candidate event name per line (also tests every InEvent/OutEvent in inventory/sar_areas.tsv
if that file is given as a names file).
"""
import glob
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from cpk import CPK  # noqa: E402
from dat import parse_dat  # noqa: E402


def fnv1_32(name):
    h = 2166136261
    for c in name.lower().encode("ascii", "replace"):
        h = (h * 16777619) & 0xFFFFFFFF
        h ^= c
    return h


def bnk_objects(b):
    """Yield (type, id) for each HIRC object; also returns bank id from BKHD."""
    p = 0
    bank_id = None
    out = []
    while p + 8 <= len(b):
        tag, size = b[p:p + 4], struct.unpack_from("<I", b, p + 4)[0]
        body = b[p + 8:p + 8 + size]
        if tag == b"BKHD" and len(body) >= 8:
            bank_id = struct.unpack_from("<I", body, 4)[0]
        elif tag == b"HIRC":
            n = struct.unpack_from("<I", body, 0)[0]
            q = 4
            for _ in range(n):
                if q + 9 > len(body):
                    break
                t, sz = body[q], struct.unpack_from("<I", body, q + 1)[0]
                oid = struct.unpack_from("<I", body, q + 5)[0]
                out.append((t, oid))
                q += 5 + sz
        p += 8 + size
    return bank_id, out


def main():
    data_dir, tsv, out_path = sys.argv[1:4]
    name_files = sys.argv[4:]
    banks = []  # (where, bnkname, bytes)
    want = {}
    for line in open(tsv, encoding="utf-8").read().splitlines()[1:]:
        cpk, path = line.split("\t")[:2]
        if path.endswith(".dat"):
            want.setdefault(cpk, []).append(path)
    for cpk, paths in sorted(want.items()):
        c = CPK(os.path.join(data_dir, cpk))
        ents = {e.path: e for e in c.files}
        for p in paths:
            e = ents[p]
            # only DATs that list a .bnk: peek name table cheaply by full read (DATs are small except dtt)
            b = c.read(e)
            try:
                items = parse_dat(b)
            except ValueError:
                continue
            for n, off, size in items:
                if n.endswith(".bnk"):
                    banks.append((cpk + ":" + p, n, b[off:off + size]))
    for f in glob.glob(os.path.join(data_dir, "sound", "**", "*.bnk"), recursive=True):
        banks.append(("loose", os.path.relpath(f, data_dir), open(f, "rb").read()))
    events = {}
    with open(out_path, "w", encoding="utf-8") as o:
        o.write("where\tbank\tbank_id\tn_events\tn_objects\n")
        for where, n, b in banks:
            bid, objs = bnk_objects(b)
            evs = [i for t, i in objs if t == 4]
            for i in evs:
                events.setdefault(i, []).append(n)
            o.write("%s\t%s\t%s\t%d\t%d\n" % (where, n, bid, len(evs), len(objs)))
    print("banks:", len(banks), "distinct event ids:", len(events))
    names = []
    for nf in name_files:
        for line in open(nf, encoding="utf-8").read().splitlines():
            if nf.endswith("sar_areas.tsv"):
                f = line.split("\t")
                if len(f) > 6:
                    names += [f[5], f[6]]
            else:
                names.append(line.strip())
    seen = set()
    hit = miss = 0
    for nm in names:
        if not nm or nm in seen or nm in ("InEvent", "OutEvent", "None"):
            continue
        seen.add(nm)
        h = fnv1_32(nm)
        if h in events:
            hit += 1
            print("HIT\t%s\t%08x\t%s" % (nm, h, ",".join(sorted(set(events[h])))))
        else:
            miss += 1
    print("tested", len(seen), "hits", hit, "misses", miss)


if __name__ == "__main__":
    main()
