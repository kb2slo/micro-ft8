#!/usr/bin/env python3
"""FT4 sent late: how often jt9 decodes a message whose first tones were dropped, in white noise.

A transmission primed before it, in its own slot (docs/architecture/radio.md, Prime an RF-sensing amplifier on a
band change), starts late and drops its first whole tones (tx_skip_tones_whole()). This scores what that costs at
the other end: ft8_lib's FT4 waveform for one message, placed at the period's 0.5 s, its first N of 105 tones
zeroed, white noise added at a set SNR in 2500 Hz, then `jt9 -5 -d 3` on each try.

  python3 tools/decode_bench/score_ft4_late.py [--snr -22 -23 -24 -25] [--skip 0 6 11 16 22 33] [--tries 100]

Prints a row for each SNR and tone count: decodes of tries, and jt9's mean reported SNR. jt9 reports about 7 dB
above the SNR set here, so a table is read by jt9's figure for the same message with nothing dropped. Needs `jt9`
on PATH and a C compiler (`cc`, or set CC) to build ft8_lib's gen_ft8 from components/ft8_lib/vendor. Work files
go in a temporary directory and are removed.
"""
import argparse
import concurrent.futures as cf
import glob
import math
import os
import random
import shutil
import struct
import subprocess
import tempfile
import wave

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
VENDOR = os.path.join(ROOT, "components", "ft8_lib", "vendor")
MESSAGE = "K1ABC W9XYZ R-15"
RATE = 12000
PERIOD = 90000            # 7.5 s at 12 kHz
SYMBOL = 576              # 48 ms
TONES = 105               # FT4_NN
START = 6000              # the first tone at 0.5 s


def build_gen(work):
    exe = os.path.join(work, "gen_ft8")
    srcs = [os.path.join(VENDOR, "demo", "gen_ft8.c")]
    for d in ("ft8", "common", "fft"):
        srcs += sorted(glob.glob(os.path.join(VENDOR, d, "*.c")))
    cc = os.environ.get("CC", "cc")
    subprocess.run([cc, "-O2", "-I", VENDOR] + srcs + ["-lm", "-o", exe], check=True, capture_output=True)
    return exe


def reference(work):
    """The message's FT4 signal alone, as floats: gen_ft8 centres it in the period."""
    wav = os.path.join(work, "ref.wav")
    subprocess.run([build_gen(work), MESSAGE, wav, "1000", "-ft4"], check=True, capture_output=True)
    with wave.open(wav) as w:
        raw = w.readframes(w.getnframes())
    x = struct.unpack("<%dh" % (len(raw) // 2), raw)
    n = TONES * SYMBOL
    lead = (PERIOD - n) // 2
    return [v / 32767.0 for v in x[lead:lead + n]]


def cell(sig, skip, snr, tries, seed, work):
    d = tempfile.mkdtemp(dir=work)
    rnd = random.Random(seed)
    power = sum(v * v for v in sig) / len(sig)
    sigma = math.sqrt(power * 2500 / (RATE / 2) / 10 ** (snr / 10))
    files = []
    for t in range(tries):
        y = [rnd.gauss(0, sigma) for _ in range(PERIOD)]
        for i in range(skip * SYMBOL, len(sig)):
            y[START + i] += sig[i]
        k = 20000 / max(abs(v) for v in y)
        f = os.path.join(d, "%06d.wav" % t)
        with wave.open(f, "wb") as w:
            w.setnchannels(1)
            w.setsampwidth(2)
            w.setframerate(RATE)
            w.writeframes(struct.pack("<%dh" % PERIOD, *[int(v * k) for v in y]))
        files.append(f)
    out = subprocess.run(["jt9", "-5", "-d", "3"] + files, cwd=d, capture_output=True, text=True).stdout
    hits = [line for line in out.splitlines() if MESSAGE in line]
    shutil.rmtree(d)
    snrs = [int(line.split()[1]) for line in hits]
    return len(hits), (sum(snrs) / len(snrs) if snrs else None)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--snr", type=float, nargs="+", default=[-22, -23, -24, -25])
    ap.add_argument("--skip", type=int, nargs="+", default=[0, 6, 11, 16, 22, 33])
    ap.add_argument("--tries", type=int, default=100)
    a = ap.parse_args()
    work = tempfile.mkdtemp()
    try:
        sig = reference(work)
        cells = [(snr, skip) for snr in a.snr for skip in a.skip]
        with cf.ProcessPoolExecutor() as pool:
            futs = {(snr, skip): pool.submit(cell, sig, skip, snr, a.tries, skip * 1000 + int(snr * 10) + 7, work)
                    for snr, skip in cells}
        print("set SNR  tones lost  decoded  jt9 SNR")
        for snr, skip in cells:
            ok, mean = futs[(snr, skip)].result()
            print("%7.1f  %10d  %3d/%-3d  %s" % (snr, skip, ok, a.tries, "%.1f" % mean if mean is not None else "-"))
    finally:
        shutil.rmtree(work)


if __name__ == "__main__":
    main()
