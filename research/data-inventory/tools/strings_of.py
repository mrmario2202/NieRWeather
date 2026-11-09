"""Print printable ASCII strings (>= N chars) from a CPK entry or its DAT sub-file. Read-only.
usage: python -I strings_of.py <cpk> <cpk_path> [<inner_name>] [--min N] [--max K]
"""
import os, re, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from cpk import CPK
from dat import parse_dat
sys.stdout.reconfigure(encoding="utf-8")
args = [a for a in sys.argv[1:]]
mn = int(args[args.index("--min") + 1]) if "--min" in args else 6
mx = int(args[args.index("--max") + 1]) if "--max" in args else 200
args = [a for i, a in enumerate(args) if a not in ("--min", "--max") and (i == 0 or args[i - 1] not in ("--min", "--max"))]
c = CPK(args[0])
e = [x for x in c.files if x.path.lower() == args[1].lower()][0]
b = c.read(e)
if len(args) > 2:
    for n, o, s in parse_dat(b):
        if n == args[2]:
            b = b[o:o + s]
            break
seen = []
for m in re.finditer(rb"[\x20-\x7e]{%d,}" % mn, b):
    t = m.group().decode()
    if t not in seen:
        seen.append(t)
print("\n".join(seen[:mx]))
