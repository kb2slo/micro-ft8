#!/usr/bin/env python3
"""HL2 power levels against the SWR they read (docs/architecture/hl2.md, Transmit, Tune): at which output does
the HL2's own SWR reading stop being true?

Sets the station's Transmit power to each level in turn and lets a CQ go out twice at each, through the
sidekick, as the web app would. It TRANSMITS, on the air, as the station's licensee: run it only as, or with,
the control operator at the station, on an antenna the HL2 is known to be safe into (or a dummy load), and pass
--i-am-the-control-operator to say so. It ends its CQ and puts the channels and level back however it stops.

  python3 tools/hl2_swr_levels.py micro-ft8.local 14074000:100,1000 7074000:500,5000 \
      --restore 5000 --i-am-the-control-operator

A step is <FT8 dial in Hz>:<milliwatts>[,<milliwatts>...]: the station listens to that one FT8 channel for the
step (its channels list replaced whole), and the list in force at the start is put back at the end. --restore is
the level in milliwatts to leave it at.

The readings are not this script's: record the main board's console beside it (tools/p4_console.py). Each
`HL2 tx` line there has the level the transmission was set to and the mean of both power words over all of it,
and hl2_swr() of the two is the SWR. A band's first transmission at a level goes out under it, which is a
reading between two levels for free. A transmission already handed to the radio when a level is written goes
out at the old one, so take each line's level from the line. What this prints is the TX HUD's figure, to follow
the run by. Someone may answer the CQ: the station works them, and those transmissions are readings too.

Uses the pairing token webapp/tools/sidekick.py caches; claim one first (webapp/tools/install_app.py does).
"""
import json
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "webapp" / "tools"))
import sidekick  # noqa: E402

PER_LEVEL = 2          # transmissions counted at each level
STEP_TIMEOUT_S = 150   # for those two to complete
DRAIN_TIMEOUT_S = 200  # for a QSO in the queue to end before a band change


def dial_of(fq):
    """A step's dial in Hz as the station holds it: to the 100 Hz a channel names (one decimal of kHz), so the
    channels list written, the CQ called and the queue entry's fq are one value."""
    return (int(fq) + 50) // 100 * 100


def channel_of(hz):
    """The channels list of one FT8 channel on a dial in Hz (dial_of()): "FT8@14074", "FT8@21074.3"."""
    return "FT8@%d" % (hz // 1000) if hz % 1000 == 0 else "FT8@%d.%d" % (hz // 1000, hz % 1000 // 100)


class Stop(Exception):
    pass


class Station:
    def __init__(self, host):
        self.base = sidekick.resolve_base(host)
        self.token = sidekick.load_token()
        if not self.token:
            raise Stop("no cached pairing token")
        self.seq = None
        self.queue = {}       # eid -> (entry, last seen)
        self.active = False
        self.last = None      # the HUD event last seen while active
        self.done = []        # transmissions completed: (text, pw, swr, aborted, reason)

    def call(self, method, path, body=None):
        # A read is asked again when the sidekick is slow to answer; a write is sent once.
        for tries_left in (2, 1, 0) if method == "GET" else (0,):
            try:
                status, reply = sidekick.http(method, sidekick.url(self.base, path), token=self.token,
                                              body=body.encode() if body is not None else None,
                                              content_type="text/plain" if body is not None else None, timeout=10)
                break
            except sidekick.SidekickError:
                if not tries_left:
                    raise
                time.sleep(2.0)
        if status == 401:
            raise Stop("the sidekick refused the cached token (401)")
        return status, reply.decode(errors="replace")

    def config(self):
        return json.loads(self.call("GET", "/api/config")[1])

    def put(self, line):
        status, reply = self.call("PUT", "/api/config", line + "\n")
        print(f"  PUT {line}: {status} {reply.strip()[:80]}", flush=True)
        if status != 200:
            raise Stop(f"the station refused {line}: {reply.strip()[:120]}")

    def poll(self):
        path = "/api/events?since=%d" % self.seq if self.seq is not None else "/api/state?slots=1"
        try:
            data = json.loads(self.call("GET", path)[1])
        except (sidekick.SidekickError, ValueError) as e:
            print(f"  (poll: {e})", flush=True)
            return
        now = time.time()
        for e in data.get("events", []):
            self.seq = max(self.seq or 0, e.get("s", 0))
            if e.get("d") == 2:
                if e.get("st") == 6:
                    self.queue.pop(e["eid"], None)
                else:
                    self.queue[e["eid"]] = (e, now)
            elif e.get("d") == 4:
                if e.get("active") and not e.get("nk"):
                    self.active = True
                    if e.get("aborted"):
                        raise Stop(f"transmission aborted: {e.get('reason')!r} ({e.get('x')})")
                    if e.get("pw", -1) >= 0 or self.last is None or self.last.get("x") != e.get("x"):
                        self.last = e
                elif self.active:
                    self.active = False
                    last = self.last or {}
                    self.done.append((last.get("x"), last.get("pw"), last.get("swr")))
                    print(f"  sent: {last.get('x')}  HUD {last.get('pw', -1) / 10:.1f} W, SWR {last.get('swr', -1) / 100:.2f}",
                          flush=True)
                    self.last = None
                elif e.get("aborted") and e.get("reason"):
                    raise Stop(f"transmission stopped: {e.get('reason')!r}")
        if "seq" in data:
            self.seq = max(self.seq or 0, data["seq"])
        for eid in [k for k, (_, seen) in self.queue.items() if now - seen > 6]:
            del self.queue[eid]

    def wait(self, what, until, timeout_s):
        end = time.time() + timeout_s
        while time.time() < end:
            self.poll()
            if until():
                return
            time.sleep(1.0)
        raise Stop(f"timed out waiting for {what}")

    def cq_entry(self):
        for eid, (e, _) in self.queue.items():
            if e.get("x") == "CQ":
                return eid, e
        return None, None

    def end_cq(self):
        self.wait("the transmitter to be idle", lambda: not self.active, 40)
        eid, _ = self.cq_entry()
        if eid is not None:
            status, reply = self.call("POST", "/api/queue/cancel", str(eid))
            print(f"  CQ ended (entry {eid}): {status} {reply.strip()[:60]}", flush=True)
        self.wait("the queue to empty", lambda: not self.queue and not self.active, DRAIN_TIMEOUT_S)


def main():
    args = [a for a in sys.argv[1:] if a != "--i-am-the-control-operator"]
    if len(args) == len(sys.argv) - 1 or "--restore" not in args or args.index("--restore") < 2:
        sys.exit(__doc__)
    host = args[0]
    restore_mw = args[args.index("--restore") + 1]
    plan = [a.split(":") for a in args[1:args.index("--restore")]]
    st = Station(host)
    restore_channels = st.config().get("channels", "")
    try:
        for _ in range(4):
            st.poll()
            time.sleep(1.0)
        for step_fq, levels in plan:
            cfg = st.config()
            fq = str(dial_of(step_fq))
            channels = channel_of(int(fq))
            if cfg.get("channels") != channels:
                print(f"channels {cfg.get('channels')} -> {channels}", flush=True)
                st.end_cq()
                st.put(f"channels={channels}")
                st.wait("the HL2 on the new channel",
                        lambda: (lambda c: c.get("channels") == channels and c.get("hl2") == "streaming" and c.get("cat_ready") == "1")(st.config()),
                        30)
                time.sleep(3.0)
            for mw in levels.split(","):
                st.wait("the transmitter to be idle", lambda: not st.active, 40)
                st.put(f"hl2_power_mw={mw}")
                if st.config().get("hl2_power_mw") != mw:
                    raise Stop(f"the station does not hold {mw} mW")
                st.poll()
                eid, entry = st.cq_entry()
                if eid is None or str(entry.get("fq")) != fq:
                    if eid is not None:
                        st.end_cq()
                    status, reply = st.call("POST", "/api/cq", f"FT8 {fq}")
                    print(f"  CQ called on {fq}: {status} {reply.strip()[:60]}", flush=True)
                    if status != 200:
                        raise Stop(f"CQ refused: {reply.strip()[:120]}")
                print(f"{channels}, {mw} mW: waiting for {PER_LEVEL} transmissions", flush=True)
                had = len(st.done)
                st.wait(f"{PER_LEVEL} transmissions at {mw} mW", lambda: len(st.done) >= had + PER_LEVEL and not st.active,
                        STEP_TIMEOUT_S)
        print("measurement done", flush=True)
    except (Stop, sidekick.SidekickError) as e:
        print(f"STOPPED: {e}", flush=True)
    finally:
        # Leave nothing queued by this run, and the station as it is asked to be left.
        try:
            st.end_cq()
        except (Stop, sidekick.SidekickError) as e:
            print(f"  (ending the CQ: {e})", flush=True)
        try:
            if restore_channels and st.config().get("channels") != restore_channels:
                st.put(f"channels={restore_channels}")
            st.put(f"hl2_power_mw={restore_mw}")
        except (Stop, sidekick.SidekickError) as e:
            print(f"  RESTORE FAILED: {e}", flush=True)
        cfg = st.config()
        print(f"left on {cfg.get('channels')} ({cfg.get('band_name')}), {cfg.get('hl2_power_mw')} mW; queue {list(st.queue)}",
              flush=True)


if __name__ == "__main__":
    main()
