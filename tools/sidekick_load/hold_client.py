#!/usr/bin/env python3
"""Clients that ask and never take the reply: for SECONDS, N connections at a time each GET one of PATHS
(comma-separated, taken in turn) with a small receive buffer, read nothing for HOLD seconds, then say how the
sidekick left the connection and close it. The sidekick cuts each reply at its send deadline, and what it then
does with the bytes it could not send is what this shows (docs/architecture/sidekick.md, Tasks and cores).
One line per connection to stdout: UTC time it opened, path, bytes that had arrived, and `reset`, `closed` or
`open`. README.md says how it is used beside probe.py and heap.py.

    python3 tools/sidekick_load/hold_client.py http://192.168.50.128 180 12 /app.html 60"""
import socket, sys, threading, time, urllib.parse

host, seconds = sys.argv[1], float(sys.argv[2])
n = int(sys.argv[3]) if len(sys.argv) > 3 else 12
paths = (sys.argv[4] if len(sys.argv) > 4 else "/app.html").split(",")
hold = float(sys.argv[5]) if len(sys.argv) > 5 else 60
u = urllib.parse.urlsplit(host); addr, port = u.hostname, u.port or 80
end = time.time() + seconds
out = threading.Lock()


def say(t0, path, text):
    with out:
        print(f"{time.strftime('%H:%M:%S', time.gmtime(t0))} {path} {text}", flush=True)


def left(s):
    """What arrived while nothing was read, and how the connection stands: read it out without waiting."""
    got = 0
    s.settimeout(0.2)
    try:
        while True:
            b = s.recv(65536)
            if not b:
                return f"{got} B closed"
            got += len(b)
    except socket.timeout:
        return f"{got} B open"
    except ConnectionError:
        return f"{got} B reset"


def one(i):
    k = i
    while time.time() < end:
        t0 = time.time(); path = paths[k % len(paths)]; k += 1
        s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        # Before connect, so the window advertised in the handshake is already small.
        s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 1024)
        s.settimeout(10)
        try:
            s.connect((addr, port))
            s.sendall(f"GET {path} HTTP/1.1\r\nHost: {addr}\r\nAccept-Encoding: gzip\r\nConnection: close\r\n\r\n".encode())
            time.sleep(max(0.0, min(hold, end - time.time())))
            say(t0, path, left(s))
        except OSError as e:
            say(t0, path, f"FAIL {type(e).__name__}")
            time.sleep(1)
        finally:
            s.close()


threads = [threading.Thread(target=one, args=(i,), daemon=True) for i in range(n)]
for t in threads:
    t.start(); time.sleep(0.25)  # not all in one instant: the sidekick's accept queue is short
for t in threads:
    t.join()
