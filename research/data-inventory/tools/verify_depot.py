"""Compare game folder files against a Steam depot manifest (read-only).

Reports: files missing/size-mismatch/sha1-mismatch vs the manifest, and files on disk
that are NOT in the manifest (i.e. added by the user / mods).

usage: python -I verify_depot.py <manifest> <game_root> [--sha]
"""
import hashlib
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from steam_manifest import read_manifest  # noqa: E402


def sha1(path):
    h = hashlib.sha1()
    with open(path, "rb") as f:
        while True:
            b = f.read(8 << 20)
            if not b:
                break
            h.update(b)
    return h.hexdigest()


def main():
    man, root = sys.argv[1], sys.argv[2]
    do_sha = "--sha" in sys.argv
    entries = {r["name"].replace("\\", "/").lower(): r for r in read_manifest(man)}
    for name, r in sorted(entries.items()):
        if r["flags"] & 64:  # directory
            continue
        p = os.path.join(root, r["name"])
        if not os.path.exists(p):
            print("MISSING\t%s" % r["name"])
            continue
        st = os.stat(p)
        if st.st_size != r["size"]:
            print("SIZE\t%s\tdisk=%d depot=%d" % (r["name"], st.st_size, r["size"]))
            continue
        if do_sha:
            h = sha1(p)
            print("%s\t%s" % ("OK" if h == r["sha"] else "SHA_MISMATCH", r["name"]), flush=True)
    for dp, dn, fn in os.walk(root):
        for f in fn:
            rel = os.path.relpath(os.path.join(dp, f), root).replace("\\", "/")
            if rel.lower() not in entries:
                st = os.stat(os.path.join(dp, f))
                print("EXTRA\t%s\t%d" % (rel, st.st_size))


if __name__ == "__main__":
    main()
