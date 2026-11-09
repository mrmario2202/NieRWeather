"""Tile PNG previews (from wtp_preview.py) into a labelled contact sheet. Needs Pillow (venv).
usage: python contact_sheet.py <out.png> <cell_px> <png> [<png> ...]
"""
import os
import sys
from PIL import Image, ImageDraw

out, cell = sys.argv[1], int(sys.argv[2])
files = sys.argv[3:]
cols = min(8, max(1, len(files)))
rows = (len(files) + cols - 1) // cols
sheet = Image.new("RGB", (cols * cell, rows * (cell + 14)), (40, 40, 40))
d = ImageDraw.Draw(sheet)
for k, f in enumerate(files):
    im = Image.open(f).convert("RGBA")
    im.thumbnail((cell, cell))
    bg = Image.new("RGBA", im.size, (90, 30, 90, 255))  # magenta-ish backdrop shows alpha
    bg.alpha_composite(im)
    x, y = (k % cols) * cell, (k // cols) * (cell + 14)
    sheet.paste(bg.convert("RGB"), (x, y + 14))
    d.text((x + 2, y + 1), os.path.basename(f)[:-4], fill=(255, 255, 0))
sheet.save(out)
print(out, len(files))
