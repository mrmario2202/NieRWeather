"""Index every EST/SST record in every effect/*.eff in the CPKs: texture refs, particle counts. Read-only.
usage: python -I eff_index.py <game_data_dir> <cpk_files.tsv> <out.tsv>
Columns: eff, inner, record, types, tex_file, tex_idx, mesh, fwk_particles
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from cpk import CPK  # noqa: E402
from dat import parse_dat  # noqa: E402
from est_info import parse_est, summarise  # noqa: E402


def main():
    data_dir, tsv, out = sys.argv[1:4]
    want = {}
    for line in open(tsv, encoding="utf-8").read().splitlines()[1:]:
        cpk, path = line.split("\t")[:2]
        if path.lower().endswith(".eff") or path.lower().endswith(".evn"):
            want.setdefault(cpk, []).append(path)
    n = 0
    with open(out, "w", encoding="utf-8") as o:
        o.write("eff\tinner\trecord\ttypes\ttex_file\ttex_idx\tmesh\tfwk_particles\n")
        for cpk, paths in sorted(want.items()):
            c = CPK(os.path.join(data_dir, cpk))
            ents = {e.path: e for e in c.files}
            for p in paths:
                b = c.read(ents[p])
                try:
                    items = parse_dat(b)
                except ValueError:
                    continue
                for name, off, size in items:
                    if not name.endswith((".est", ".sst")):
                        continue
                    try:
                        recs = parse_est(b[off:off + size])
                    except Exception:
                        continue
                    for i, r in enumerate(recs):
                        s = summarise(r)
                        o.write("%s\t%s\t%d\t%s\t%s\t%s\t%s\t%s\n" % (
                            p, name, i, s["types"], s.get("tex_file", ""), s.get("tex_idx", ""),
                            s.get("mesh", ""), s.get("particles", "")))
                        n += 1
    print(n, "records")


if __name__ == "__main__":
    main()
