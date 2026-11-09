"""Minimal `strings` replacement (ASCII + UTF-16LE). Read-only.

Usage: python -I strings_dump.py <file> [minlen] > out.txt
Each line: <file-offset-hex> <A|W> <string>
"""
import re
import sys


def main(path, minlen=5):
    data = open(path, "rb").read()
    out = sys.stdout
    for m in re.finditer(rb"[\x20-\x7e]{%d,}" % minlen, data):
        out.write(f"{m.start():08x} A {m.group().decode('ascii')}\n")
    for m in re.finditer(rb"(?:[\x20-\x7e]\x00){%d,}" % minlen, data):
        out.write(f"{m.start():08x} W {m.group().decode('utf-16le')}\n")


if __name__ == "__main__":
    main(sys.argv[1], int(sys.argv[2]) if len(sys.argv) > 2 else 5)
