#!/usr/bin/env python3
"""Sends the network a burst of COUNT multicast packets of BYTES each, REPEATS times, and prints the sidekick's
free heap, its lowest since it started and its count of failed allocations after each. Every frame sent to a
group reaches every station's WiFi driver, joined to that group or not, and the driver holds each in memory
taken from the heap until lwIP has looked at it, so this is what any device on the network can do to the
sidekick's memory (docs/architecture/sidekick.md, Tasks and cores). Reads only: it needs no pairing token.
A burst also fills the 2.4 GHz channel for as long as it lasts, about a second for 100 packets of 1,400
bytes, so the web app and anything else on that channel slow down while it runs.

    python3 tools/sidekick_load/rx_burst.py http://192.168.50.128 40 1400 [3]"""
import json
import socket
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "webapp" / "tools"))
from sidekick import SidekickError, die, http, resolve_base, url  # noqa: E402

GROUP = ("239.255.255.250", 1900)  # SSDP's: a group every home network carries and the sidekick has not joined

if len(sys.argv) not in (4, 5) or not all(a.isdigit() for a in sys.argv[2:]):
    die("usage: rx_burst.py <sidekick> <count> <bytes> [repeats]")
count, size = int(sys.argv[2]), int(sys.argv[3])
repeats = int(sys.argv[4]) if len(sys.argv) > 4 else 1


def heap():
    for _ in range(5):
        try:
            status, body = http("GET", url(base, "/api/config"), timeout=5)
            if status == 200:
                c = json.loads(body)
                return f"free {c['sk_heap_free']} lowest {c['sk_heap_min']} failed {c['sk_alloc_fails']}"
        except (SidekickError, OSError, ValueError, KeyError):
            pass
        time.sleep(1)
    return "no answer"


try:
    base = resolve_base(sys.argv[1])
except SidekickError as e:
    die(str(e))
sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
sock.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_TTL, 1)  # this network only
print(f"before: {heap()}")
for n in range(repeats):
    for _ in range(count):
        sock.sendto(b"x" * size, GROUP)
    time.sleep(2)
    print(f"burst {n + 1}: {heap()}")
