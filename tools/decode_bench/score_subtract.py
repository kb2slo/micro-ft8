#!/usr/bin/env python3
"""Score decode_recall configurations against jt9 on 12 kHz slot WAVs, crowded stations apart from clear.

  python3 tools/decode_bench/score_subtract.py CONV_DIR [--jobs 10] [--config "NAME=FLAGS" ...]

CONV_DIR holds the *_12k.wav conversions tools/decode_bench/score_ab.py writes (its image files are
skipped); failing those, or with --every-wav, every 12 kHz *.wav under it. jt9's decodes (`jt9 -8 -d 3`) are cached in CONV_DIR/jt9_truth.json
(--truth-cache names another file) with its version, since that run is the slow one. A jt9 message is "crowded" when another jt9 message of the slot is stronger
and within --near-hz (30) of it; the rest are "clear". Each configuration prints its recall of both,
its extras (messages jt9 did not decode), and what it gained and lost against the first configuration.
The first configuration is the firmware's settings unless --config names another.
"""
import argparse
import glob
import json
import os
import re
import subprocess
import tempfile
import wave
from multiprocessing import Pool

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OURS = os.path.join(ROOT, "tools", "decode_recall", "decode_recall")
LINE = re.compile(r"^\s*\d{4,6}\s+([-+]?\d+)\s+([-+]?\d+\.\d+)\s+(\d+)\s+~\s+(.*?)\s*$")


def decode(cmd):
    """{message: [snr, dt, hz]} from one decoder's WSJT-X-style lines."""
    with tempfile.TemporaryDirectory() as tmp:  # jt9 writes its own files into its cwd
        out = subprocess.run(cmd, capture_output=True, text=True, cwd=tmp).stdout
    msgs = {}
    for line in out.splitlines():
        m = LINE.match(line)
        if m:
            text = re.sub(r"\s+a\d$", "", m.group(4)).strip()  # jt9's AP-pass marker
            msgs.setdefault(text, [int(m.group(1)), float(m.group(2)), int(m.group(3))])
    return msgs


def is_12k(path):
    try:
        with wave.open(path) as w:
            return w.getframerate() == 12000
    except (wave.Error, EOFError):
        return False


def run_jt9(wav):
    return wav, decode(["jt9", "-8", "-d", "3", wav])


def run_ours(job):
    wav, flags = job
    return wav, decode([OURS, *flags, wav])


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("conv_dir")
    ap.add_argument("--jobs", type=int, default=4)
    ap.add_argument("--near-hz", type=float, default=30)
    ap.add_argument("--config", action="append", default=[], help='"NAME=decode_recall flags", repeatable')
    ap.add_argument("--every-wav", action="store_true", help="score every 12 kHz WAV under CONV_DIR")
    ap.add_argument("--truth-cache", help="where jt9's decodes are kept (default CONV_DIR/jt9_truth.json)")
    ap.add_argument("--list-extras", action="store_true",
                    help="list each extra, and whether jt9 decoded its text or both its calls in another slot")
    a = ap.parse_args()
    wavs = sorted(w for w in glob.glob(os.path.join(a.conv_dir, "*_12k.wav")) if "_image_" not in w)
    if not wavs or a.every_wav:
        wavs = sorted(w for w in glob.glob(os.path.join(a.conv_dir, "**", "*.wav"), recursive=True) if is_12k(w))
    wavs = [os.path.abspath(w) for w in wavs]  # each decoder runs in a directory of its own
    cache = a.truth_cache or os.path.join(a.conv_dir, "jt9_truth.json")
    with Pool(a.jobs) as pool:
        if os.path.exists(cache):
            truth = json.load(open(cache))["slots"]
        else:
            truth = {os.path.relpath(w, a.conv_dir): m for w, m in pool.map(run_jt9, wavs)}
            dpkg = subprocess.run(["dpkg-query", "-W", "-f=${Version}", "wsjtx"], capture_output=True, text=True)
            json.dump({"jt9": "jt9 -8 -d 3", "wsjtx_package": dpkg.stdout.strip() or "unknown", "slots": truth},
                      open(cache, "w"))
        configs = [("firmware", [])] if not a.config else []
        for c in a.config:
            name, _, flags = c.partition("=")
            configs.append((name, flags.split()))
        runs = [(name, {os.path.relpath(w, a.conv_dir): m for w, m in pool.map(run_ours, [(w, flags) for w in wavs])})
                for name, flags in configs]

    crowded = set()
    for slot, msgs in truth.items():
        for text, (snr, _, hz) in msgs.items():
            if any(o != text and s > snr and abs(h - hz) < a.near_hz for o, (s, _, h) in msgs.items()):
                crowded.add((slot, text))
    all_truth = {(slot, t) for slot, msgs in truth.items() for t in msgs}
    clear = all_truth - crowded
    print(f"{a.conv_dir}: {len(wavs)} slots, jt9 {len(all_truth)} messages ({len(all_truth) / len(wavs):.1f}/slot), "
          f"crowded {len(crowded)}, clear {len(clear)}")
    texts = {}
    calls = {}
    for slot, msgs in truth.items():
        for t in msgs:
            texts.setdefault(t, set()).add(slot)
            for word in t.split()[:2]:
                calls.setdefault(word, set()).add(slot)
    base = None
    for name, res in runs:
        got = {(slot, t) for slot, msgs in res.items() for t in msgs}
        hits = got & all_truth
        extras = got - all_truth
        line = (f"  {name:24s} {len(got) / len(wavs):5.1f}/slot  recall {100 * len(hits) / len(all_truth):5.1f}%  "
                f"crowded {len(hits & crowded):4d}/{len(crowded)} ({100 * len(hits & crowded) / max(1, len(crowded)):4.1f}%)  "
                f"clear {len(hits & clear):4d}/{len(clear)} ({100 * len(hits & clear) / max(1, len(clear)):4.1f}%)  "
                f"extras {len(extras)}")
        if base is None:
            base = hits
        else:
            line += f"  vs first +{len(hits - base)}/-{len(base - hits)}"
        print(line)
        if a.list_extras:
            known = 0
            for slot, t in sorted(extras):
                words = t.split()[:2]
                seen = ("same text elsewhere" if texts.get(t, set()) - {slot} else
                        "both calls elsewhere" if len(words) == 2 and all(calls.get(w) for w in words) else "unknown")
                known += seen != "unknown"
                print(f"      extra {slot} {res[slot][t]} {t}  [{seen}]")
            print(f"      {known} of {len(extras)} extras carry text or calls jt9 decoded in another slot")


if __name__ == "__main__":
    main()
