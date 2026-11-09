"""Usage: python -I list_cpk.py <out_dir> <cpk> [<cpk> ...]  -> writes <out_dir>/<cpkname>.txt listing."""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from nier_formats import Cpk  # noqa: E402

out_dir = sys.argv[1]
os.makedirs(out_dir, exist_ok=True)
for p in sys.argv[2:]:
    c = Cpk(p)
    name = os.path.basename(p)
    with open(os.path.join(out_dir, name + ".txt"), "w", encoding="utf-8") as f:
        for full, off, fs, es in c.files:
            f.write("%s\t%d\t%d\n" % (full, fs, es))
    print(name, len(c.files), "files; header keys:", {k: c.header[k] for k in ("TocOffset", "ContentOffset", "Files", "Align") if k in c.header})
