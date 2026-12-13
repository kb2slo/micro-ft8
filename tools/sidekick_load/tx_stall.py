#!/usr/bin/env python3
"""Asks a sidekick to stop transmitting for SECONDS (1 to 300; only a restart ends it sooner): the fault of
2026-12-10 and 2026-12-12 on demand (sidekick/main/tx_stall.h). With OVER, only frames longer than that many
bytes are dropped, so connections still open and their replies do not leave. With LEAVE, the heap transmit
buffers come from is also held down to that many free bytes (OVER 1514 then drops nothing, and the shortage is
all there is). The web app loses the station
for that long; the main board, the radio and a QSO under way carry on. Needs the pairing token, cached or
claimed with the sidekick's button (webapp/tools/sidekick.py). README.md says how it is used beside probe.py
and heap.py.

    python3 tools/sidekick_load/tx_stall.py http://192.168.50.128 60 [200 [1024]]"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "webapp" / "tools"))
from sidekick import AuthError, SidekickError, die, http, resolve_base, url, with_token_retry  # noqa: E402

if len(sys.argv) not in (3, 4, 5) or not all(a.isdigit() for a in sys.argv[2:]):
    die("usage: tx_stall.py <sidekick> <seconds> [over-bytes [leave-bytes]]")
seconds = int(sys.argv[2])
over = int(sys.argv[3]) if len(sys.argv) > 3 else 0
leave = int(sys.argv[4]) if len(sys.argv) > 4 else 0


def ask(token):
    path = f"/api/debug/tx-stall?s={seconds}&over={over}&leave={leave}"
    status, body = http("POST", url(base, path), token=token, body=b"", timeout=10)
    if status == 401:
        raise AuthError("401")
    if status != 200:
        die(f"refused: {status} {body.decode(errors='replace')}")
    print(f"asked: {body.decode()}")


try:
    base = resolve_base(sys.argv[1])
    with_token_retry(base, 120, ask)
except SidekickError as e:
    die(str(e))
