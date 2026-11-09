"""Usage: python -I exe_strings.py <binary> <out_txt> [minlen]
Dump printable ASCII strings (like `strings`) from a binary, read-only."""
import re
import sys

src, out = sys.argv[1], sys.argv[2]
n = int(sys.argv[3]) if len(sys.argv) > 3 else 4
with open(src, "rb") as f:
    data = f.read()
rx = re.compile(rb"[\x20-\x7e]{%d,}" % n)
with open(out, "w", encoding="ascii", errors="replace") as g:
    for m in rx.finditer(data):
        g.write("%08x %s\n" % (m.start(), m.group().decode("ascii")))
