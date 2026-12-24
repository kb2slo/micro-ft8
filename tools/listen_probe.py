#!/usr/bin/env python3
"""Drive Listen from a workstation and record what comes back (docs/architecture/listen.md).

Asks the station to listen (POST /api/listen, with the cached pairing token, repeated as a page repeats it), reads
its stream (GET /api/listen/data) for a while, then gives the radio back. It prints what arrived and how evenly,
and can keep the audio as a WAV and the waterfall as rows of bytes, so a measurement the docs record can be run
again:

  python3 tools/listen_probe.py --center 14250000 --rate 384000 --carrier 14074000 --seconds 30 --wav /tmp/a.wav

Taking the radio stops FT8 for as long as this runs. It never transmits: Listen cannot.
"""
from __future__ import annotations

import argparse
import struct
import sys
import threading
import time
import wave
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "webapp" / "tools"))
import sidekick  # noqa: E402

KIND_STATUS, KIND_ROW, KIND_AUDIO = 1, 2, 3


def ulaw_decode(byte: int) -> int:
    u = ~byte & 0xFF
    x = (((u & 0x0F) << 3) + 0x84) << ((u >> 4) & 7)
    x -= 0x84
    return -x if u & 0x80 else x


ULAW = [ulaw_decode(b) for b in range(256)]


def parse_status(p: bytes) -> dict:
    gen, rate, center, lo, hi, carrier, side, bins, floor, level, lna, flags, lost = struct.unpack("<xBBIIIIBHhbbBH", p)
    return {"gen": gen, "rate": [48000, 96000, 192000, 384000][rate & 3], "center": center, "view": (lo, hi),
            "carrier": carrier, "side": ["usb", "lsb", "am"][side] if side < 3 else side, "bins": bins, "floor_db": floor, "level_db": level, "lna_db": lna,
            "overload": bool(flags & 1), "audio": bool(flags & 2), "locked": bool(flags & 4), "alone": "upper" if flags & 8 else "lower" if flags & 16 else "", "lost": lost}


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--host", default="micro-ft8.local")
    ap.add_argument("--rate", type=int, default=192000, choices=[48000, 96000, 192000, 384000])
    ap.add_argument("--center", type=int, required=True, help="the receiver's centre, Hz")
    ap.add_argument("--view", type=int, nargs=2, metavar=("LO", "HI"), help="the waterfall's edges, Hz (default: the whole stream)")
    ap.add_argument("--carrier", type=int, default=0, help="the audio's carrier, Hz; 0 for none")
    ap.add_argument("--lsb", action="store_true")
    ap.add_argument("--am", action="store_true", help="AM: wider audio, at 12 kHz")
    ap.add_argument("--seconds", type=float, default=15.0)
    ap.add_argument("--poll-ms", type=int, default=200)
    ap.add_argument("--wav", help="write the audio here (16-bit, at 6 kHz, or 12 kHz with --am)")
    ap.add_argument("--rows", help="write the waterfall here: each row its bytes, 1024 a row")
    ap.add_argument("--poll-timeout", type=float, default=0.8,
                    help="give a read up after this many seconds and ask again, as the page does (default 0.8)")
    ap.add_argument("--trace", help="write a line a poll here: when it ended (s), how long it took (ms), its bytes, "
                                    "1 if the reader had fallen out of the ring, the audio samples it brought and the samples missing before them")
    args = ap.parse_args()

    base = sidekick.resolve_base(args.host)
    lo, hi = args.view if args.view else (args.center - args.rate // 2, args.center + args.rate // 2)
    body = f"on {args.rate} {args.center} {lo} {hi} {args.carrier} {'am' if args.am else 'lsb' if args.lsb else 'usb'}".encode()
    audio_rate = 12000 if args.am else 6000

    def post(text: bytes) -> bytes:
        def once(token: str) -> bytes:
            status, reply = sidekick.http("POST", sidekick.url(base, "/api/listen"), token=token, body=text, timeout=8)
            if status == 401:
                raise sidekick.AuthError("401")
            return reply
        return sidekick.with_token_retry(base, 120.0, once)

    reply = post(body)
    print("start:", reply.decode(errors="replace"))
    if b'"ok":true' not in reply.replace(b" ", b""):
        return 1
    since = None
    rows_since = 0xFFFFFFF0
    rows_lost = 0
    began = time.monotonic()
    gave_up = 0
    last_ok = began
    longest_quiet = 0.0
    # The keep-alive is the page's: every 3 s, beside the reads and not between them.
    stop = threading.Event()

    def keep() -> None:
        while not stop.wait(3.0):
            try:
                post(body)
            except Exception as exc:  # a lost one is the next one's to make good
                print("keep-alive failed:", exc)
    threading.Thread(target=keep, daemon=True).start()
    trace: list[tuple[float, float, int, int, int, int]] = []
    audio: list[int] = []
    rows: dict[tuple[int, int], bytearray] = {}
    done_rows: list[bytes] = []
    statuses: list[dict] = []
    polls = lost_polls = gaps = 0
    audio_next = None
    sizes: list[int] = []
    waits: list[float] = []
    first_audio_at = None
    try:
        while time.monotonic() - began < args.seconds:
            t0 = time.monotonic()
            got = missing = 0
            # The first read asks from a place the ring cannot hold, so it starts at the oldest it has.
            try:
                status, data = sidekick.http("GET", sidekick.url(base, f"/api/listen/data?since={since if since is not None else 0xFFFFFFF0}&rows={rows_since}"), timeout=args.poll_timeout)
            except (OSError, sidekick.SidekickError) as exc:
                status, data = 0, b""
                gave_up += 1
            waits.append(time.monotonic() - t0)
            polls += 1
            if status != 200 or len(data) < 9:
                trace.append((time.monotonic() - began, waits[-1] * 1000, 0, 0, 0, 0))
                time.sleep(args.poll_ms / 1000)
                continue
            longest_quiet = max(longest_quiet, time.monotonic() - last_ok)
            last_ok = time.monotonic()
            nxt, rows_nxt, flags = struct.unpack_from("<IIB", data, 0)
            fell = since is not None and bool(flags & 1)
            if fell:
                lost_polls += 1
            rows_lost += 1 if since is not None and flags & 2 else 0
            since = nxt
            rows_since = rows_nxt
            sizes.append(len(data))
            at = 9
            while at < len(data):
                n = data[at]
                p = data[at + 1:at + 1 + n]
                at += 1 + n
                if p[0] == KIND_STATUS and len(p) == 29:
                    statuses.append(parse_status(p))
                elif p[0] == KIND_ROW:
                    gen, row, offset = struct.unpack_from("<BHH", p, 1)
                    buf = rows.setdefault((gen, row), bytearray(1024))
                    buf[offset:offset + len(p) - 6] = p[6:]
                    if offset + len(p) - 6 >= 1024:
                        done_rows.append(bytes(rows.pop((gen, row))))
                elif p[0] == KIND_AUDIO:
                    first, = struct.unpack_from("<I", p, 1)
                    if audio_next is not None and first != audio_next:
                        gaps += 1
                        if first > audio_next and first - audio_next < 10 * audio_rate:
                            audio.extend([0] * (first - audio_next))
                            missing += first - audio_next
                    if first_audio_at is None:
                        first_audio_at = time.monotonic() - began
                    audio_next = first + len(p) - 5
                    audio.extend(ULAW[b] for b in p[5:])
                    got += len(p) - 5
            trace.append((time.monotonic() - began, waits[-1] * 1000, len(data), int(fell), got, missing))
            if len(data) < 3500:
                time.sleep(args.poll_ms / 1000)
    finally:
        stop.set()
        print("stop:", post(b"off").decode(errors="replace"))
    took = time.monotonic() - began
    print(f"{took:.1f} s: {polls} polls ({lost_polls} behind the audio ring, {rows_lost} behind the rows), reply {min(sizes, default=0)}..{max(sizes, default=0)} bytes, "
          f"slowest poll {max(waits, default=0) * 1000:.0f} ms")
    print(f"rows {len(done_rows)} ({len(done_rows) / took:.1f}/s), audio {len(audio)} samples ({len(audio) / took:.0f}/s), "
          f"{gaps} gap(s), first audio after {first_audio_at if first_audio_at is None else round(first_audio_at, 2)} s")
    if waits:
        w = sorted(waits)
        print(f"poll time: median {w[len(w) // 2] * 1000:.0f} ms, 95% {w[int(len(w) * 0.95)] * 1000:.0f} ms, 99% {w[int(len(w) * 0.99)] * 1000:.0f} ms; "
              f"over 0.5 s: {sum(1 for x in w if x > 0.5)}, over 1 s: {sum(1 for x in w if x > 1.0)}; "
              f"audio missing {sum(t[5] for t in trace) / audio_rate:.2f} s in all; "
              f"{gave_up} read(s) given up after {args.poll_timeout} s, longest with no reply {longest_quiet:.1f} s")
    if args.trace:
        Path(args.trace).write_text("".join(f"{t:.3f} {ms:.0f} {n} {fell} {got} {missing}\n" for t, ms, n, fell, got, missing in trace))
        print("wrote", args.trace)
    if statuses:
        print("first status:", statuses[0])
        print("last status: ", statuses[-1])
    if args.wav and audio:
        with wave.open(args.wav, "wb") as w:
            w.setnchannels(1)
            w.setsampwidth(2)
            w.setframerate(audio_rate)
            w.writeframes(struct.pack(f"<{len(audio)}h", *audio))
        print("wrote", args.wav)
    if args.rows and done_rows:
        Path(args.rows).write_bytes(b"".join(done_rows))
        print("wrote", args.rows, len(done_rows), "rows")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
