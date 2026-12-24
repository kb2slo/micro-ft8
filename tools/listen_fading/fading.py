#!/usr/bin/env python3
"""Listen's AM detector on a shortwave station that fades, with another station 5 kHz above it.

  python3 tools/listen_fading/fading.py speech.f32 music.f32

The two files are any programme, mono float32 at 48 kHz, 45 s or more: the first is the station listened to, the
second the next station's. Each goes out as AM at 80% and through its own two-path channel, each path fading as
Watterson's model has it (a complex Gaussian gain, its Doppler spectrum Gaussian); noise is added, and
components/listen_dsp hears the result (hear.cpp, built here with g++). A line a case says how long the loop was
locked, how long one sideband was heard alone, and two measures against the programme as it was sent:

  distance   the spectrum's distance from the programme's, in dB: the RMS, over 21 ms pieces and twenty bands
             from 200 to 4,400 Hz, of the level's error in each band the programme has something in
  pauses     what is heard in the programme's pauses, in dB against what is heard while it speaks

Needs numpy and a C++ compiler. The numbers in docs/architecture/listen.md came from this.
"""
import os
import subprocess
import sys
import tempfile

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
AUDIO_HZ, STREAM_HZ, CARRIER_HZ, NEXT_HZ = 12000, 48000, 3000, 5000
SECONDS = 45
CHANNELS = [("steady", 0.0, 0.0), ("moderate: 1 ms, 0.5 Hz", 1.0, 0.5), ("poor: 2 ms, 1 Hz", 2.0, 1.0)]


def programme(path):
    x = np.fromfile(path, dtype=np.float32)[: STREAM_HZ * SECONDS].astype(float)
    taps = np.sinc(2 * 4500 / STREAM_HZ * (np.arange(255) - 127)) * np.kaiser(255, 8)
    x = np.convolve(x, taps / taps.sum(), "same")[::4]
    return x / np.abs(x).max()


def fading(n, spread_hz, rng):
    """A path's gain: complex Gaussian, its Doppler spectrum Gaussian and spread_hz wide at two sigma."""
    if spread_hz == 0:
        return np.ones(n, complex)
    m = n // 120 + 400  # made at 100 Hz and drawn out to 12 kHz
    w = (rng.standard_normal(m) + 1j * rng.standard_normal(m)) / np.sqrt(2)
    t = np.arange(-200, 201) / 100.0
    h = np.exp(-2 * (np.pi * spread_hz / 2 * t) ** 2)
    g = np.convolve(w, h / np.sqrt((h**2).sum()), "same")
    at = np.arange(n) / 120.0 + 100
    return np.interp(at, np.arange(m), g.real) + 1j * np.interp(at, np.arange(m), g.imag)


def station(p, delay_ms, spread_hz, rng):
    s = 1 + 0.8 * p
    d = int(round(delay_ms * AUDIO_HZ / 1000))
    if d == 0:
        return fading(len(s), spread_hz, rng) * s
    late = np.concatenate([np.ones(d), s[:-d]])
    return (fading(len(s), spread_hz, rng) * s + fading(len(s), spread_hz, rng) * late) / np.sqrt(2)


def to_stream(r, offset_hz):
    z = np.zeros(4 * len(r), complex)
    z[::4] = 4 * r
    taps = np.sinc(2 * 5500 / STREAM_HZ * (np.arange(255) - 127)) * np.kaiser(255, 9)
    x = np.convolve(z, taps / taps.sum(), "same")
    return x * np.exp(2j * np.pi * offset_hz * np.arange(len(x)) / STREAM_HZ)


def spectra(x, n=256, hop=64):
    w = np.hanning(n + 1)[:n]
    at = np.arange(n)[None, :] + hop * np.arange((len(x) - n) // hop)[:, None]
    return np.abs(np.fft.rfft(x[at] * w, axis=1)) ** 2


def measure(heard, sent):
    a, b = heard[AUDIO_HZ : 21 * AUDIO_HZ], sent[AUDIO_HZ : 21 * AUDIO_HZ]
    lag = int(np.argmax(np.abs(np.fft.irfft(np.fft.rfft(a) * np.conj(np.fft.rfft(b)))[:2000])))
    heard = heard[lag:]
    n = min(len(heard), len(sent))
    heard, sent = heard[5 * AUDIO_HZ : n - AUDIO_HZ], sent[5 * AUDIO_HZ : n - AUDIO_HZ]
    f = np.fft.rfftfreq(256, 1 / AUDIO_HZ)
    edges = np.geomspace(200, 4400, 21)

    def bands(p):
        return np.stack([p[:, (f >= lo) & (f < hi)].sum(1) for lo, hi in zip(edges[:-1], edges[1:])], 1)

    y, x = bands(spectra(heard)), bands(spectra(sent))
    energy = x.sum(1)
    speaking, pause = energy > energy.max() * 1e-3, energy < energy.max() * 1e-5
    gain = y[speaking].sum() / x[speaking].sum()
    error = np.clip(10 * np.log10((y[speaking] / gain + 1e-9) / (x[speaking] + 1e-9)), -30, 30)
    held = x[speaking] > x[speaking].max(1, keepdims=True) * 1e-3
    return np.sqrt((error**2)[held].mean()), 10 * np.log10(y[pause].sum(1).mean() / y[speaking].sum(1).mean())


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    rng = np.random.default_rng(11)
    ours, theirs = programme(sys.argv[1]), programme(sys.argv[2])
    n = min(len(ours), len(theirs))
    ours, theirs = ours[:n], theirs[:n]
    with tempfile.TemporaryDirectory() as tmp:
        hear = os.path.join(tmp, "hear")
        subprocess.run(["g++", "-DHOST_MOCK", "-O2", "-I" + ROOT + "/components/listen_dsp/include",
                        "-I" + ROOT + "/components/iq_frontend/include", HERE + "/hear.cpp", "-x", "c",
                        ROOT + "/components/listen_dsp/listen_dsp.c", ROOT + "/components/iq_frontend/iq_frontend.c",
                        "-o", hear, "-lm"], check=True)
        print("%-24s %4s %10s %7s %6s %6s %9s %7s" % ("channel", "C/N", "next", "locked", "upper", "lower", "distance", "pauses"))
        for name, delay_ms, spread_hz in CHANNELS:
            for cn_db in (40, 25):
                for next_db in (None, 0, 12):
                    x = to_stream(station(ours, delay_ms, spread_hz, rng), CARRIER_HZ)
                    if next_db is not None:
                        x += 10 ** (next_db / 20) * to_stream(station(theirs, delay_ms, spread_hz, rng), CARRIER_HZ + NEXT_HZ)
                    # C/N: the carrier's mean power against the noise in 9 kHz.
                    sigma = 10 ** (-cn_db / 20) * np.sqrt(STREAM_HZ / 9000.0)
                    x += sigma * (rng.standard_normal(len(x)) + 1j * rng.standard_normal(len(x))) / np.sqrt(2)
                    iq = np.empty(2 * len(x), np.float32)
                    iq[0::2], iq[1::2] = 0.003 * x.real, 0.003 * x.imag
                    iq.tofile(tmp + "/in.iq")
                    said = subprocess.run([hear, tmp + "/in.iq", tmp + "/out.s16"], check=True, capture_output=True, text=True).stdout.split()
                    distance, pauses = measure(np.fromfile(tmp + "/out.s16", dtype=np.int16) / 32768.0, ours)
                    print("%-24s %4d %10s %6s%% %5s%% %5s%% %6.1f dB %4.0f dB" % (
                        name, cn_db, "none" if next_db is None else "%+d dB" % next_db, said[0], said[1], said[2], distance, pauses), flush=True)


if __name__ == "__main__":
    main()
