"""Usage: python -I extract_selected.py <hashmap.dart> <out_root> <cpk> <regex> [<cpk> <regex> ...]

Extracts CPK entries whose path matches <regex> into <out_root>/<cpkname>/<path>, then
recursively unpacks DAT/DTT/EFF containers (*_unpacked/), PAK -> *.xml, BXM/GAD/SAR/SEQ -> *.xml.
Only reads the CPKs; writes only below <out_root>.
"""
import os
import re
import sys
import json

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import nier_formats as nf  # noqa: E402

BXM_EXT = {".bxm", ".gad", ".sar", ".seq", ".vca", ".sab"}
CONTAINER_EXT = {".dat", ".dtt", ".eff", ".evn", ".eft"}


def unpack(path, depth=0):
    ext = os.path.splitext(path)[1].lower()
    with open(path, "rb") as f:
        data = f.read()
    if data[:4] == b"DAT\0" and depth < 4:
        outd = path + "_unpacked"
        os.makedirs(outd, exist_ok=True)
        names = []
        for name, blob in nf.dat_files(data):
            p = os.path.join(outd, name)
            with open(p, "wb") as g:
                g.write(blob)
            names.append(name)
            unpack(p, depth + 1)
        with open(os.path.join(outd, "_order.json"), "w") as g:
            json.dump(names, g, indent=1)
    elif ext == ".pak":
        outd = path + "_xml"
        os.makedirs(outd, exist_ok=True)
        info = []
        for i, (typ, blob) in enumerate(nf.pak_files(data)):
            try:
                xml = nf.yax_to_xml(blob)
            except Exception as e:  # keep going
                xml = "<!-- yax decode error %s -->" % e
            with open(os.path.join(outd, "%d.xml" % i), "w", encoding="utf-8") as g:
                g.write(xml)
            info.append({"i": i, "type": typ})
        with open(os.path.join(outd, "_pakinfo.json"), "w") as g:
            json.dump(info, g)
    elif ext in BXM_EXT and data[:4] in (b"BXM\0", b"XML\0"):
        try:
            xml = nf.bxm_to_xml(data)
            with open(path + ".xml", "w", encoding="utf-8") as g:
                g.write(xml)
        except Exception as e:
            print("bxm fail", path, e)


def main():
    nf.load_hashes(sys.argv[1])
    out_root = sys.argv[2]
    args = sys.argv[3:]
    for cpk_path, rx in zip(args[0::2], args[1::2]):
        c = nf.Cpk(cpk_path)
        r = re.compile(rx)
        base = os.path.join(out_root, os.path.basename(cpk_path))
        n = 0
        for ent in c.files:
            if not r.search(ent[0]):
                continue
            p = os.path.join(base, ent[0].replace("/", os.sep))
            os.makedirs(os.path.dirname(p), exist_ok=True)
            with open(p, "wb") as g:
                g.write(c.read(ent))
            unpack(p)
            n += 1
        print(os.path.basename(cpk_path), "extracted", n)


main()
