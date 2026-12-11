#!/usr/bin/env python3
"""Sidekick soak: watch the sidekick's network link for hours (docs/architecture/sidekick.md, Tasks and cores).

Once a minute: a burst of pings and one GET of /api/config, one CSV line. A minute is "wedged" when under half
the pings are answered, or the read fails, is cut off or takes over 5 s (it takes about half a second on a good
link), which is how the WiFi transmit wedge of 2026-12-09 looked from outside: requests reached the sidekick and
its replies did not leave. The line carries what the
sidekick says of itself when it can be read (uptime, signal, channel, access point, heap, TCP slots), so a weak
link and a stuck driver can be told apart, and a restart shows as its frame count starting over. Each minute
also pings a control, the default gateway unless --control names one, so a bad minute on this machine's own
link reads apart from one on the sidekick's: a minute counts as wedged only when the control answered. The
control shows this machine's path to the router and nothing of the sidekick's band: from a machine on 5 or
6 GHz or on a cable it stays clean while 2.4 GHz is weak or busy, so read sk_rssi beside it. The fault holds for
minutes on end and a marginal link drops single ones, so the summary gives the longest run of wedged samples
beside their count.

    python3 tools/sidekick_soak.py [--host http://micro-ft8.local] [--hours 48] [--out soak.csv] [--control ADDR]

Prints a line when a wedge starts or ends and when the sidekick restarts, and a summary each hour and at the
end. Appends to --out, so a run that is stopped and started again keeps one file. The machine running it must
stay awake: a sleeping watcher reads as a gap in the times, never as a wedge.
"""
import argparse, csv, datetime, http.client, json, os, platform, re, socket, subprocess, sys, time, urllib.parse

PINGS = 10
PING_WAIT_S = 2
READ_TIMEOUT_S = 15
READ_SLOW_MS = 5000
FIELDS = ["utc", "pings_sent", "pings_ok", "ping_ms_avg", "read_ms", "read", "wedged", "control_ok", "sk_fw_version",
          "sk_uptime",
          "sk_rssi", "sk_channel", "sk_bssid", "sk_heap_free", "sk_heap_min", "sk_tcp_used", "sk_tcp_held_peak",
          "sk_httpd_held_peak_ms", "sk_send_cuts", "sk_frames_ok"]


def ping(addr):
    """(answered, mean ms or '') for PINGS pings, by the system's ping, which needs no privilege."""
    win = platform.system() == "Windows"
    cmd = ["ping", "-n" if win else "-c", str(PINGS)]
    if win:
        cmd += ["-w", str(PING_WAIT_S * 1000)]
    else:
        cmd += ["-i", "0.2", "-W", str(PING_WAIT_S * 1000 if platform.system() == "Darwin" else PING_WAIT_S)]
    try:
        out = subprocess.run(cmd + [addr], capture_output=True, text=True, timeout=PINGS * (PING_WAIT_S + 1) + 5).stdout
    except (subprocess.TimeoutExpired, OSError):
        return 0, ""
    times = [float(t) for t in re.findall(r"time[=<]([\d.]+)", out)]
    return len(times), (f"{sum(times) / len(times):.0f}" if times else "")


def default_gateway():
    """The default route's gateway, or None: asked of the system, since no portable call gives it."""
    try:
        if platform.system() == "Windows":
            out = subprocess.run(["route", "print", "0.0.0.0"], capture_output=True, text=True, timeout=10).stdout
            m = re.search(r"^\s*0\.0\.0\.0\s+0\.0\.0\.0\s+(\d+\.\d+\.\d+\.\d+)", out, re.M)
        elif platform.system() == "Darwin":
            out = subprocess.run(["route", "-n", "get", "default"], capture_output=True, text=True, timeout=10).stdout
            m = re.search(r"gateway:\s*(\d+\.\d+\.\d+\.\d+)", out)
        else:
            out = subprocess.run(["ip", "route", "show", "default"], capture_output=True, text=True, timeout=10).stdout
            m = re.search(r"default via (\d+\.\d+\.\d+\.\d+)", out)
        return m.group(1) if m else None
    except (subprocess.TimeoutExpired, OSError):
        return None


def read_config(addr, port):
    """(ms, 'ok' | 'cut' | 'failed', the reply's fields)."""
    t0 = time.time()
    c = http.client.HTTPConnection(addr, port, timeout=READ_TIMEOUT_S)
    try:
        c.request("GET", "/api/config")
        body = c.getresponse().read()
    except Exception:
        return (time.time() - t0) * 1000, "failed", {}
    finally:
        c.close()
    ms = (time.time() - t0) * 1000
    try:
        return ms, "ok", json.loads(body)
    except ValueError:
        return ms, "cut", {}


def resolve(host, last):
    try:
        return socket.gethostbyname(host)
    except OSError:
        return last  # mDNS is multicast and the first thing a poor link loses: keep the address


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--host", default="http://micro-ft8.local")
    ap.add_argument("--hours", type=float, default=48)
    ap.add_argument("--every", type=float, default=60, help="seconds between samples (default 60)")
    ap.add_argument("--out", default="soak.csv")
    ap.add_argument("--control", help="an address pinged beside the sidekick (default: the default gateway)")
    args = ap.parse_args()
    u = urllib.parse.urlsplit(args.host)
    port = u.port or 80
    addr = resolve(u.hostname, None)
    if not addr:
        sys.exit(f"cannot resolve {u.hostname}")
    new = not os.path.exists(args.out) or os.path.getsize(args.out) == 0
    f = open(args.out, "a", newline="")
    w = csv.DictWriter(f, fieldnames=FIELDS)
    if new:
        w.writeheader()
    say = lambda t: print(datetime.datetime.now().strftime("%m-%d %H:%M"), t, flush=True)
    control = args.control or default_gateway()
    if not control:
        sys.exit("no default gateway found: name a control with --control")
    say(f"watching {args.host} ({addr}) for {args.hours:g} h, every {args.every:g} s, into {args.out}; control {control}")
    end = time.time() + args.hours * 3600
    n = wedged_n = restarts = 0
    run = longest = 0
    in_wedge = False
    last_frames = None
    hour_n = hour_wedged = 0
    next_hour = time.time() + 3600
    try:
        while time.time() < end:
            t0 = time.time()
            addr = resolve(u.hostname, addr)
            ok, avg = ping(addr)
            ms, how, cfg = read_config(addr, port)
            control_ok, _ = ping(control)
            # Not this machine's own link: the control answered in the same minute.
            wedged = (ok * 2 < PINGS or how != "ok" or ms > READ_SLOW_MS) and control_ok * 2 >= PINGS
            row = {"utc": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
                   "pings_sent": PINGS, "pings_ok": ok, "ping_ms_avg": avg, "read_ms": f"{ms:.0f}", "read": how,
                   "wedged": int(wedged), "control_ok": control_ok}
            row.update({k: cfg.get(k, "") for k in FIELDS if k.startswith("sk_")})
            w.writerow(row)
            f.flush()
            n += 1; hour_n += 1
            wedged_n += wedged; hour_wedged += wedged
            run = run + 1 if wedged else 0
            longest = max(longest, run)
            frames = int(cfg["sk_frames_ok"]) if str(cfg.get("sk_frames_ok", "")).isdigit() else None
            if frames is not None and last_frames is not None and frames < last_frames:
                restarts += 1
                say(f"the sidekick restarted (uptime {cfg.get('sk_uptime')})")
            if frames is not None:
                last_frames = frames
            if wedged != in_wedge:
                in_wedge = wedged
                say(f"WEDGED: {ok}/{PINGS} pings, config read {how} in {ms:.0f} ms, control {control_ok}/{PINGS}" if wedged else
                    f"recovered: {ok}/{PINGS} pings, config read in {ms:.0f} ms, uptime {cfg.get('sk_uptime')}")
            if time.time() >= next_hour:
                say(f"hour: {hour_wedged} of {hour_n} minutes wedged; uptime {cfg.get('sk_uptime', '?')}, "
                    f"signal {cfg.get('sk_rssi', '?')} dBm, channel {cfg.get('sk_channel', '?')}")
                hour_n = hour_wedged = 0
                next_hour += 3600
            time.sleep(max(0, args.every - (time.time() - t0)))
    except KeyboardInterrupt:
        pass
    say(f"done: {n} samples, {wedged_n} wedged, longest run {longest}, {restarts} restart(s) seen")


if __name__ == "__main__":
    main()
