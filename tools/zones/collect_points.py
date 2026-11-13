"""Collect world-space sample points per open-world room from extracted HAP XML scripts.
Writes points.tsv (room, x, y, z, kind, scale_x, scale_z) and prints per-room bounds."""
import os, re, sys, glob, statistics

EX = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "research", "church-toolchain", "extracted")
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "points.tsv")
ROOMS = ["r100", "r110", "r120", "r130", "r140", "r150", "r160", "r170", "r200"]

val_rx = re.compile(r"<value>\s*<code str=\"([^\"]+)\">[^<]*</code>\s*<position>([^<]+)</position>(?:\s*<rotation>[^<]*</rotation>)?(?:\s*<scale>([^<]+)</scale>)?", re.S)
pos_rx = re.compile(r"<position>([-0-9.e ]+)</position>")

rows = []
for room in ROOMS:
    dirs = glob.glob(os.path.join(EX, "*", "st*", room + ".dat_unpacked"))
    files = []
    for d in dirs:
        files += glob.glob(os.path.join(d, "**", "*.xml"), recursive=True)
    for f in files:
        try:
            t = open(f, encoding="utf-8", errors="replace").read()
        except OSError:
            continue
        for m in val_rx.finditer(t):
            kind = m.group(1).split("::")[-1]
            p = [float(v) for v in m.group(2).split()[:3]]
            sc = [float(v) for v in m.group(3).split()[:3]] if m.group(3) else [0, 0, 0]
            rows.append((room, *p, kind, sc[0], sc[2], os.path.basename(os.path.dirname(f)) + "/" + os.path.basename(f)))

with open(OUT, "w", encoding="utf-8") as g:
    g.write("room\tx\ty\tz\tkind\tsx\tsz\tsrc\n")
    for r in rows:
        g.write("\t".join(str(v) for v in r) + "\n")

for room in ROOMS:
    pts = [r for r in rows if r[0] == room and not (r[1] == 0 and r[3] == 0)]
    if not pts:
        print(room, "no points")
        continue
    xs = [r[1] for r in pts]; zs = [r[3] for r in pts]; ys = [r[2] for r in pts]
    print(f"{room}: n={len(pts):5d}  x[{min(xs):8.0f},{max(xs):8.0f}] med {statistics.median(xs):7.0f}   "
          f"z[{min(zs):8.0f},{max(zs):8.0f}] med {statistics.median(zs):7.0f}   y med {statistics.median(ys):6.0f}")
