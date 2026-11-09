"""Map world-grid tiles (wd1/wd3 gWXXYY) to zones using labelled player positions. Read-only.

Hex grid (flat-top, R=100) derived from N2B2N approxMapOffsets (verified below):
    centre_x = 150*(XX-12) ;  centre_z = 86.6025*(XX + 2*YY - 46)   (game coords, y up)
Labelled points = sub-phase player positions (ph*/p*_sub.bxm) whose ID/comment names a zone.

usage: python -I zone_map.py <cpk_files.tsv> <subphases.tsv> <approxMapOffsets.py.txt> <out.tsv>
"""
import ast
import math
import re
import sys
from collections import Counter, defaultdict

ZONES = [  # (zone, regex over "ID comment"), first match wins
    ("Factory", r"RobotM|Robot_Mountain|ロボット山|工場"),
    ("Bunker", r"[Bb]unker|[Bb]anker|[Bb]uker|バンカ"),
    ("Tower", r"Tower|塔"),
    ("CopiedCity", r"Copy_City|コピー都市|大虚構都市"),
    ("AlienShip", r"Alien_Ship|エイリアンシップ"),
    ("AmusementPark", r"Amusement|Park_|遊園地|オペラ"),
    ("PascalVillage", r"Pascal_Village|パスカル"),
    ("ForestKingdom", r"Forest|森"),
    ("FloodedCity", r"Submerge|Kaiju|水没都市"),
    ("Desert", r"Desert|Danchi|砂漠|団地"),
    ("ResistanceCamp", r"Resistance_Camp|ResiCamp|GotoCamp|レジスタンス"),
    ("Mall(CityRuins)", r"ShopM|ショッピングモール"),
    ("CityRuins", r"Ruined|City_|廃墟都市"),
]


def tile_center(code):
    xx, yy = int(code[2:4]), int(code[4:6])
    return 150.0 * (xx - 12), 86.6025 * (xx + 2 * yy - 46)


def main():
    tsv, subs, offs, out = sys.argv[1:5]
    tiles = sorted({l.split("\t")[1].split("/")[1][:6] for l in open(tsv, encoding="utf-8").read().splitlines()[1:]
                    if re.match(r"wd[13]/g[0-9]{5}\.dat$", l.split("\t")[1])})
    src = open(offs, encoding="utf-8").read()
    ref = ast.literal_eval(src[src.index("{"):src.rindex("}") + 1])
    worst = 0.0
    for t, (bx, by, _) in ref.items():
        if t[1] in "13":
            cx, cz = tile_center(t)
            worst = max(worst, math.hypot(cx - bx, cz + by))  # game z = -blender y
    print("formula vs N2B2N offsets: max error %.2f over %d tiles" % (worst, sum(1 for t in ref if t[1] in "13")))
    pts = []
    for line in open(subs, encoding="utf-8").read().splitlines()[1:]:
        f = line.split("\t")
        if len(f) < 5:
            continue
        txt = f[1] + " " + f[3]
        p = f[4].split()
        if len(p) < 3:
            continue
        x, y, z = map(float, p[:3])
        if x == 0 and z == 0:
            continue
        zone = next((zn for zn, rx in ZONES if re.search(rx, txt)), None)
        if zone:
            pts.append((zone, x, y, z, f[1]))
    cents = {t: tile_center(t) for t in tiles if t[1] == "1"}
    votes = defaultdict(Counter)
    for zone, x, y, z, sid in pts:
        t = min(cents, key=lambda k: (cents[k][0] - x) ** 2 + (cents[k][1] - z) ** 2)
        d = math.hypot(cents[t][0] - x, cents[t][1] - z)
        if d <= 120:
            votes[t][zone] += 1
    with open(out, "w", encoding="utf-8") as o:
        o.write("tile\tcentre_x\tcentre_z\tvotes\n")
        for t in tiles:
            cx, cz = tile_center(t)
            v = votes.get(t) or votes.get("g1" + t[2:])
            o.write("%s\t%.0f\t%.0f\t%s\n" % (t, cx, cz, ",".join("%s:%d" % kv for kv in (v.most_common() if v else []))))
    print(len(tiles), "tiles;", len(pts), "labelled points")


if __name__ == "__main__":
    main()
