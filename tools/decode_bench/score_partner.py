#!/usr/bin/env python3
"""Score `decode_recall --partner-test`: a synthetic reply beside a strong station of each recorded slot.

  python3 tools/decode_bench/score_partner.py CONV_DIR [--jobs 10] [--flags "decode_recall flags"]

CONV_DIR holds 12 kHz slot WAVs as tools/decode_bench/score_ab.py writes them (*_12k.wav, image files
skipped). In each slot up to three decoded stations at 0 dB or better each get a reply placed -22, -9,
+3, +9 and +22 Hz from them, 6, 12, 18 and 24 dB under them. It prints how often the reply decoded by
the firmware's decode (A), with the stations overlapping the reply taken out of the audio and that part
of the band searched again (B), and with every station taken out and the whole band searched again (C),
by the reply's level under the station, by its offset, and by its nominal SNR (the station's SNR as we
report it, less the level). D is the control: the same reply alone in the slot's emptiest spectrum, by
the firmware's decode; "gap" is how far the nearest decoded station is from it there. What the trial is: tools/decode_recall/decode_recall.c, partner_test().
"""
import argparse
import glob
import os
import re
import statistics as st
import subprocess
from multiprocessing import Pool

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OURS = os.path.join(ROOT, "tools", "decode_recall", "decode_recall")
FIELD = re.compile(r"(\w+)=([-+]?\d+)")


def run(job):
    wav, flags = job
    out = subprocess.run([OURS, *flags, "--partner-test", wav], capture_output=True, text=True).stdout
    return [{k: int(v) for k, v in FIELD.findall(line)} for line in out.splitlines() if line.startswith("PT ")]


def table(title, trials, key, order=None):
    print(f"  {title}")
    groups = {}
    for t in trials:
        groups.setdefault(key(t), []).append(t)
    for name in (order or sorted(groups)):
        g = groups.get(name)
        if not g:
            continue
        share = lambda f: f"{sum(t[f] for t in g):5d} ({100 * sum(t[f] for t in g) / len(g):5.1f}%)"
        print(f"    {str(name):>14s}  trials {len(g):5d}  A {share('a')}  B {share('b')}  C {share('c')}  D {share('d')}")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("conv_dir")
    ap.add_argument("--jobs", type=int, default=4)
    ap.add_argument("--flags", default="--decodes 200", help="decode_recall flags for every decode")
    a = ap.parse_args()
    wavs = sorted(os.path.abspath(w) for w in glob.glob(os.path.join(a.conv_dir, "*_12k.wav")) if "_image_" not in w)
    with Pool(a.jobs) as pool:
        trials = [t for rows in pool.map(run, [(w, a.flags.split()) for w in wavs]) for t in rows]
    print(f"{a.conv_dir}: {len(wavs)} slots, {len(trials)} trials")
    table("all", trials, lambda t: "all")
    table("reply's level under the station, dB", trials, lambda t: t["level"], [-6, -12, -18, -24])
    table("reply's offset from the station, Hz", trials, lambda t: t["offset"])
    bins = ["0 or more", "-1 to -6", "-7 to -12", "-13 to -18", "-19 or less"]

    def snr_bin(t):
        snr = t["station_snr"] + t["level"]
        return bins[0] if snr >= 0 else bins[1] if snr >= -6 else bins[2] if snr >= -12 else bins[3] if snr >= -18 else bins[4]

    table("reply's nominal SNR, dB", trials, snr_bin, bins)
    table("station's SNR, dB", trials,
          lambda t: "0 to 5" if t["station_snr"] <= 5 else "6 to 11" if t["station_snr"] <= 11 else "12 or more",
          ["0 to 5", "6 to 11", "12 or more"])
    table("control's gap to the nearest station, Hz", trials,
          lambda t: "under 50" if t["gap"] < 50 else "50 to 99" if t["gap"] < 100 else "100 or more",
          ["under 50", "50 to 99", "100 or more"])
    both = [t for t in trials if t["d"]]
    print(f"  of the {len(both)} trials the control decoded: A {100 * sum(t['a'] for t in both) / max(1, len(both)):.1f}%  "
          f"B {100 * sum(t['b'] for t in both) / max(1, len(both)):.1f}%  C {100 * sum(t['c'] for t in both) / max(1, len(both)):.1f}%")
    missed = [t for t in trials if not t["a"]]
    if missed:
        print(f"  B where A missed: {len(missed)} trials, {sum(1 for t in missed if t['near'] == 0)} with no decoded "
              f"station overlapping; stations taken out, median {st.median(t['near'] for t in missed)}; "
              f"host time for B, median {st.median(t['b_us'] for t in missed) / 1000:.1f} ms")


if __name__ == "__main__":
    main()
