#!/usr/bin/env python3
"""Score the main board's slot lines from a recorded console: what each channel's decode cost and when it ended.

The console is tools/p4_console.py's recording (docs/architecture/decode.md, **Slot lines**). For each channel
in the window this prints the slots decoded against the slots the window holds, the decode time, how long after
its boundary a decode ended (`left`, negated), the units spent, the messages found and each core's busy share;
then the front ends' time in each 15 s (BDRY's `fe`), the HL2's packets and losses, and the slots not decoded.

  python3 tools/decode_bench/score_slots.py CONSOLE.jsonl [--from EPOCH] [--to EPOCH]

--from and --to are this computer's time in seconds, as the recording's `t` is: start a window a minute after
a change of channels or a restart, so a run's first slots, which wait on the stream, are left out.
"""
import argparse
import collections
import json
import re
import statistics

SLOT = re.compile(r"SLOT(\S*) \d+ c\d+ m(\d+) t\d+ dec(\d+) left(-?\d+)(?: y-?\d+)? u(\d+)p\d(!?) b(\d+)/(\d+)")
BDRY = re.compile(r"BDRY(\S*) \d+ g\d+ lost\d+ drop\d+ mon\d+ fe(\d+)")
MISSED = re.compile(r"(SKIP|BUSY|PAUSED|STALL)(\S*)")
HL2 = re.compile(r"HL2 rx packets (\d+) gaps (\d+) lost (\d+) late (\d+) ring_drops (\d+)")


def score(rows, start, end):
    """The window's figures: {channels: {name: {...}}, fe_s, packets, missed}. `rows` are {"t", "x"}."""
    slots = collections.defaultdict(list)
    fe, hl2, missed = [], [], collections.Counter()
    for row in rows:
        if not start <= row["t"] < end:
            continue
        x = row["x"]
        if m := SLOT.match(x):
            slots[m[1] or "(station)"].append(
                {"m": int(m[2]), "dec": int(m[3]), "late": -int(m[4]), "u": int(m[5]), "b0": int(m[7]), "b1": int(m[8])})
        elif m := BDRY.match(x):
            if int(m[2]) > 0:  # the station's channel carries every front end's time; the others print 0
                fe.append(int(m[2]) / 1e6)
        elif m := MISSED.match(x):
            missed[m[1] + m[2]] += 1
        elif m := HL2.match(x):
            hl2.append((row["t"],) + tuple(int(g) for g in m.groups()))
    channels = {}
    for name, v in slots.items():
        med = lambda key: statistics.median(s[key] for s in v)  # noqa: E731
        channels[name] = {
            "slots": len(v), "expected": (end - start) / (7.5 if "FT4" in name else 15.0),
            "dec_ms": med("dec"), "dec_max_ms": max(s["dec"] for s in v),
            "late_ms": med("late"), "late_max_ms": max(s["late"] for s in v),
            "after_boundary": sum(s["late"] > 0 for s in v),
            "units": med("u"), "messages": statistics.mean(s["m"] for s in v),
            "core0": med("b0"), "core1": med("b1"),
        }
    packets = None
    if len(hl2) > 1:
        a, b = hl2[0], hl2[-1]
        packets = {"n": b[1] - a[1], "per_s": (b[1] - a[1]) / (b[0] - a[0]), "gaps": b[2] - a[2],
                   "lost": b[3] - a[3], "late": b[4] - a[4], "ring_drops": b[5] - a[5]}
    return {"channels": channels, "fe_s": statistics.median(fe) if fe else None, "packets": packets,
            "missed": dict(missed)}


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("console")
    ap.add_argument("--from", dest="start", type=float, default=float("-inf"))
    ap.add_argument("--to", dest="end", type=float, default=float("inf"))
    args = ap.parse_args()
    with open(args.console) as f:
        rows = [json.loads(line) for line in f if line.strip()]
    if not rows:
        raise SystemExit(f"{args.console}: no lines")
    start, end = max(args.start, rows[0]["t"]), min(args.end, rows[-1]["t"])
    r = score(rows, start, end)
    print(f"{(end - start) / 60:.1f} min")
    print(f"{'channel':12s} {'slots':>9s} {'dec ms':>11s} {'ms after boundary':>18s} {'ended after':>11s} "
          f"{'units':>6s} {'msgs':>5s} {'core 0/1 %':>10s}")
    for name, c in sorted(r["channels"].items()):
        print(f"{name:12s} {c['slots']:4d}/{c['expected']:4.0f} {c['dec_ms']:5.0f}/{c['dec_max_ms']:5d} "
              f"{c['late_ms']:8.0f}/{c['late_max_ms']:6d}    {c['after_boundary']:11d} {c['units']:6.0f} "
              f"{c['messages']:5.1f} {c['core0']:6.0f}/{c['core1']:3.0f}")
    print("(dec and ms after boundary: median/most)")
    if r["fe_s"] is not None:
        print(f"front ends: {r['fe_s']:.2f} s of each 15 s (median)")
    if p := r["packets"]:
        print(f"HL2 packets: {p['n']} at {p['per_s']:.0f}/s, lost {p['lost']}, gaps {p['gaps']}, late {p['late']}, "
              f"ring drops {p['ring_drops']}")
    print("not decoded:", r["missed"] or "none")


if __name__ == "__main__":
    main()
