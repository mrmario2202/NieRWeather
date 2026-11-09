"""Self-test for the length decoder: linearly decode every .pdata function and
check that decoding lands exactly on the function end (or on int3/nop padding).

Usage: python -I selftest_decoder.py <exe> [max_funcs]
"""
import sys
import os

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from nier_pe import PEImage, decode  # noqa: E402


def main(path, maxf=None):
    pe = PEImage(path)
    ok = bad = err = 0
    samples = []
    funcs = pe.funcs if maxf is None else pe.funcs[:maxf]
    for (b, e) in funcs:
        ip = b
        try:
            while ip < e:
                ins = decode(pe.img, ip)
                ip += ins.length
            if ip == e:
                ok += 1
            else:
                bad += 1
                if len(samples) < 10:
                    samples.append((b, e, ip))
        except Exception as ex:  # noqa: BLE001
            err += 1
            if len(samples) < 10:
                samples.append((b, e, str(ex)))
    print(f"functions={len(funcs)} exact={ok} overshoot={bad} errors={err} "
          f"exact%={100.0 * ok / max(1, len(funcs)):.2f}")
    for s in samples:
        print("  sample:", [hex(x) if isinstance(x, int) else x for x in s])


if __name__ == "__main__":
    main(sys.argv[1], int(sys.argv[2]) if len(sys.argv) > 2 else None)
