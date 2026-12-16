#!/usr/bin/env python3
"""Writes ft8code.txt: what WSJT-X's ft8code and ft4code make of each message in messages.txt.

    python3 tests/tx_e2e/ft8code_golden/gen_ft8code_golden.py

Needs WSJT-X installed (ft8code and ft4code on PATH). Run it once, when messages.txt changes or to
re-check against a newer WSJT-X; the test (test_ft8code_golden.cpp) reads the committed ft8code.txt and
needs no WSJT-X. The file's first line names the WSJT-X version that wrote it: pass it with --version,
since neither program prints its own.

messages.txt says how a line is written. A line of ft8code.txt, tab-separated:
    mode  ours  wsjtx  decoded  i3.n3  payload  tones
`ours` is `-` for a message we only receive. `payload` is the 77 source-encoded bits (FT4: before scrambling, which is what ft8_lib's packing makes;
the tones prove the scrambling). `decoded` is what WSJT-X unpacks its own packing to: where it is not
`wsjtx`, WSJT-X did not send the message as written (free text cut at 13 characters, for one).
"""

import argparse
import pathlib
import re
import subprocess
import sys

HERE = pathlib.Path(__file__).resolve().parent
MODES = (("FT8", "ft8code", 79), ("FT4", "ft4code", 105))


def run(program, message):
    out = subprocess.run([program, message], capture_output=True, text=True, check=True).stdout
    lines = out.splitlines()
    # " 1. <message, 37 wide> <decoded, 37 wide> <err> <i3.n3> <type>"
    row = next(line for line in lines if line.startswith(" 1. "))
    decoded = row[42:79].strip()
    kind = row[79:].split()
    i3n3 = next((word for word in kind if re.fullmatch(r"\d\.\d?", word)), "?")
    payload = lines[next(i for i, line in enumerate(lines) if "77 bits" in line) + 1].strip()
    tones_at = next(i for i, line in enumerate(lines) if line.startswith("Channel symbols"))
    tones = "".join(ch for ch in lines[tones_at + 2] if ch.isdigit())
    return decoded, i3n3, payload, tones


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--version", required=True, help="the WSJT-X version installed, such as 3.0.0-rc1")
    args = parser.parse_args()
    rows = []
    for line in (HERE / "messages.txt").read_text().splitlines():
        line = line.split("#", 1)[0].rstrip()
        if not line.strip():
            continue
        ours, _, wsjtx = (part.strip() for part in line.partition("|"))
        wsjtx = wsjtx or ours
        ours = ours or "-"
        for mode, program, n_tones in MODES:
            decoded, i3n3, payload, tones = run(program, wsjtx)
            if len(payload) != 77 or len(tones) != n_tones:
                sys.exit(f"{program} {wsjtx!r}: {len(payload)} payload bits, {len(tones)} tones")
            rows.append("\t".join((mode, ours, wsjtx, decoded, i3n3, payload, tones)))
    text = f"# WSJT-X {args.version}: ft8code and ft4code. Written by gen_ft8code_golden.py; do not edit.\n"
    (HERE / "ft8code.txt").write_text(text + "\n".join(rows) + "\n")
    print(f"{len(rows)} rows")


if __name__ == "__main__":
    main()
