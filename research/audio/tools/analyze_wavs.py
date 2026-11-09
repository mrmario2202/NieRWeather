"""Objective checks for the weather-ambience WAV previews.
Usage: python -I analyze_wavs.py <wav or dir> [...] [--curve] [--json out.json]
Per file: RMS / peak / true-peak (4x) / DC / clipping / crest / BS.1770 integrated loudness /
short-term level stability / stereo correlation / spectral centroid / octave bands /
click detector / loop-seam continuity.
"""
import glob
import json
import os
import sys
import wave

import numpy as np


# ---- numpy-only replacements for the few scipy.signal pieces used (scipy is not installed) ----
def _iir_impulse(b, a, n):
    h = np.zeros(n)
    x1 = x2 = y1 = y2 = 0.0
    for i in range(n):
        x0 = 1.0 if i == 0 else 0.0
        y0 = (b[0] * x0 + b[1] * x1 + b[2] * x2 - a[1] * y1 - a[2] * y2) / a[0]
        h[i] = y0
        x2, x1, y2, y1 = x1, x0, y1, y0
    return h


def lfilter_fft(b, a, x, n_ir=1 << 15):
    """Linear (non-circular) FFT convolution with the truncated impulse response of a biquad."""
    h = _iir_impulse(b, a, n_ir)
    n = len(x) + n_ir - 1
    nf = 1 << (n - 1).bit_length()
    H = np.fft.rfft(h, nf)
    X = np.fft.rfft(x, nf, axis=0)
    y = np.fft.irfft(X * (H[:, None] if x.ndim == 2 else H), nf, axis=0)
    return y[:len(x)]


def upsample4(x):
    n = len(x)
    X = np.fft.rfft(x, axis=0)
    Y = np.zeros((2 * n + 1,) + X.shape[1:], dtype=complex)
    Y[:X.shape[0]] = X
    return np.fft.irfft(Y, 4 * n, axis=0) * 4


def welch(x, sr, nperseg=8192):
    w = np.hanning(nperseg)
    hop = nperseg // 2
    acc = np.zeros(nperseg // 2 + 1)
    cnt = 0
    for s in range(0, len(x) - nperseg + 1, hop):
        seg = x[s:s + nperseg]
        seg = (seg - seg.mean()) * w
        acc += np.abs(np.fft.rfft(seg)) ** 2
        cnt += 1
    p = acc / max(cnt, 1) / (sr * np.sum(w ** 2))
    p[1:-1] *= 2
    return np.fft.rfftfreq(nperseg, 1 / sr), p


def load(path):
    with wave.open(path, "rb") as w:
        ch, sw, sr, n = w.getnchannels(), w.getsampwidth(), w.getframerate(), w.getnframes()
        raw = w.readframes(n)
    assert sw == 2, "16-bit expected"
    x = np.frombuffer(raw, dtype="<i2").astype(np.float64) / 32768.0
    return x.reshape(-1, ch), sr


def db(v):
    return 20 * np.log10(np.maximum(v, 1e-12))


def lufs(x, sr):
    assert sr == 48000
    b1, a1 = [1.53512485958697, -2.69169618940638, 1.19839281085285], [1, -1.69065929318241, 0.73248077421585]
    b2, a2 = [1.0, -2.0, 1.0], [1, -1.99004745483398, 0.99007225036621]
    y = lfilter_fft(b2, a2, lfilter_fft(b1, a1, x))
    blk, hop = int(0.4 * sr), int(0.1 * sr)
    ms = []
    for s in range(0, len(y) - blk + 1, hop):
        ms.append(np.sum(np.mean(y[s:s + blk] ** 2, axis=0)))
    ms = np.array(ms)
    if len(ms) == 0:
        return float("nan")
    lk = -0.691 + 10 * np.log10(np.maximum(ms, 1e-20))
    g = ms[lk > -70]
    if len(g) == 0:
        return float("-inf")
    rel = -0.691 + 10 * np.log10(np.mean(g)) - 10
    g2 = ms[(lk > -70) & (lk > rel)]
    return float(-0.691 + 10 * np.log10(np.mean(g2)))


def short_term(x, sr, win=0.1):
    n = int(win * sr)
    m = len(x) // n
    seg = x[:m * n].reshape(m, n, -1)
    return db(np.sqrt(np.mean(seg ** 2, axis=(1, 2))))


def clicks(x, sr):
    """Flag single-sample discontinuities: |first difference| far above the local (5 ms) diff RMS.
    Raindrop ticks are band-limited resonances, so they raise the local diff RMS together with the
    peak; a real click is an isolated step. Reports worst ratio and count above 12x."""
    m = x.mean(axis=1)
    d = np.diff(m)
    n = int(0.005 * sr)
    k = len(d) // n
    seg = np.abs(d[:k * n]).reshape(k, n)
    loc = np.sqrt(np.mean(seg ** 2, axis=1)) + 1e-9
    # compare each block's max against the RMS of its neighbours (excluding itself)
    pad = np.pad(loc, 2, mode="edge")
    neigh = (pad[:-4] + pad[1:-3] + pad[3:-1] + pad[4:]) / 4
    ratio = seg.max(axis=1) / neigh
    return float(ratio.max()), int(np.sum(ratio > 12)), float(np.percentile(ratio, 99.9))


def seam(x, sr):
    n = int(0.05 * sr)
    w = np.concatenate([x[-n:], x[:n]])
    d = np.abs(np.diff(w.mean(axis=1)))
    jump = d[n - 1]
    local = np.sqrt(np.mean(d ** 2)) + 1e-12
    before = np.sqrt(np.mean(x[-n:] ** 2))
    after = np.sqrt(np.mean(x[:n] ** 2))
    return float(jump / local), float(db(after) - db(before))


def bands(x, sr):
    f, p = welch(x.mean(axis=1), sr, nperseg=8192)
    out = {}
    for c in [63, 125, 250, 500, 1000, 2000, 4000, 8000, 16000]:
        sel = (f >= c / np.sqrt(2)) & (f < c * np.sqrt(2))
        out[c] = float(10 * np.log10(np.sum(p[sel]) + 1e-20))
    cen = float(np.sum(f * p) / np.sum(p))
    return out, cen


def analyse(path, curve=False):
    x, sr = load(path)
    rms = np.sqrt(np.mean(x ** 2, axis=0))
    peak = np.max(np.abs(x), axis=0)
    up = upsample4(x)
    tpk = np.max(np.abs(up))
    dc = np.mean(x, axis=0)
    clip = int(np.sum(np.abs(x) >= 32766 / 32768))
    st = short_term(x, sr)
    corr = float(np.corrcoef(x[:, 0], x[:, 1])[0, 1])
    bnd, cen = bands(x, sr)
    cmax, ccount, c999 = clicks(x, sr)
    sj, sl = seam(x, sr)
    r = {
        "file": os.path.basename(path), "sec": len(x) / sr,
        "rms_dbfs": [round(float(v), 1) for v in db(rms)], "peak_dbfs": [round(float(v), 1) for v in db(peak)],
        "true_peak_dbfs": round(float(db(tpk)), 2), "dc": [float(f"{v:.2e}") for v in dc],
        "dc_rel_rms_db": round(float(db(np.max(np.abs(dc)) / max(np.min(rms), 1e-12))), 1),
        "clipped_samples": clip, "crest_db": round(float(db(np.max(peak) / np.mean(rms))), 1),
        "lufs": round(lufs(x, sr), 1), "st100ms_db_min_med_max": [round(float(np.min(st)), 1),
                                                                    round(float(np.median(st)), 1),
                                                                    round(float(np.max(st)), 1)],
        "st_max_step_db": round(float(np.max(np.abs(np.diff(st)))), 2),
        "lr_corr": round(corr, 3), "centroid_hz": round(cen), "octaves_db": {k: round(v, 1) for k, v in bnd.items()},
        "click_max_ratio": round(cmax, 1), "click_over12": ccount, "click_p999": round(c999, 2),
        "seam_jump_ratio": round(sj, 2), "seam_level_step_db": round(sl, 2),
    }
    if curve:
        r["curve_1s_db"] = [round(float(v), 1) for v in
                            db(np.sqrt(np.mean(x[:len(x) // sr * sr].reshape(-1, sr, 2) ** 2, axis=(1, 2))))]
    return r


def main():
    args = sys.argv[1:]
    curve = "--curve" in args
    jout = None
    if "--json" in args:
        jout = args[args.index("--json") + 1]
    paths = []
    for a in args:
        if a.startswith("--") or a == jout:
            continue
        paths += sorted(glob.glob(os.path.join(a, "*.wav"))) if os.path.isdir(a) else [a]
    res = [analyse(p, curve) for p in paths]
    hdr = "%-22s %5s %12s %11s %6s %6s %6s %5s %6s %18s %5s %5s %6s %6s %6s %6s" % (
        "file", "sec", "rms L/R", "peak L/R", "tpk", "LUFS", "crest", "clip", "DCrel", "st min/med/max", "step",
        "corr", "cent", "click", "seamJ", "seamdB")
    print(hdr)
    for r in res:
        print("%-22s %5.1f %5.1f/%5.1f %5.1f/%5.1f %6.1f %6.1f %6.1f %5d %6.1f %6.1f/%5.1f/%5.1f %5.2f %5.2f %6d %6.1f %6.2f %6.2f" % (
            r["file"][:22], r["sec"], r["rms_dbfs"][0], r["rms_dbfs"][1], r["peak_dbfs"][0], r["peak_dbfs"][1],
            r["true_peak_dbfs"], r["lufs"], r["crest_db"], r["clipped_samples"], r["dc_rel_rms_db"],
            *r["st100ms_db_min_med_max"], r["st_max_step_db"], r["lr_corr"], r["centroid_hz"],
            r["click_max_ratio"], r["seam_jump_ratio"], r["seam_level_step_db"]))
    print()
    for r in res:
        print("%-22s octaves(dB) %s" % (r["file"][:22], " ".join("%s:%.0f" % (k, v) for k, v in r["octaves_db"].items())))
        if curve:
            print("%-22s 1s-curve %s" % ("", r["curve_1s_db"]))
    if jout:
        json.dump(res, open(jout, "w"), indent=1)


if __name__ == "__main__":
    main()
