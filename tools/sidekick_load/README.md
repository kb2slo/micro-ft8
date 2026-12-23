# Sidekick under load

A repeatable load on the sidekick's web server, and what it measures: the lowest free heap, events latency
and page reloads. It produced the runs recorded in [TEST_PLAN.md](../../docs/TEST_PLAN.md) (Pending, the
sidekick's worker row) and in [sidekick.md](../../docs/architecture/sidekick.md), **Tasks and cores**.

One run, per build:

1. Install the build over the air, which restarts the sidekick and so resets its since-boot heap low:
   `python3 webapp/tools/install_firmware.py --image <sidekick.bin> --host <sidekick>`. Wait a minute.
2. Start these three together, for 10 minutes, with no other client on the station:
   * `node tools/sidekick_load/load.js <sidekick> 10`: three pages, each reloaded every 20 s;
   * `python3 tools/sidekick_load/probe.py <sidekick> 600 0.5 probe.log`: an events read every 0.5 s;
   * `python3 tools/sidekick_load/heap.py <sidekick> 10.5 heap.jsonl`: `/api/config`'s heap and server facts every 5 s.
3. Read the last line of `heap.jsonl` (`sk_heap_min`, `sk_heap_largest`, `sk_httpd_held_peak_ms`), the
   slowest lines of `probe.log`, and the reload times in the load's output.

**Run each build at least twice.** The heap low is one worst moment in ten minutes, and on 2026-11-16 the
same image gave 46,664 and 23,344 bytes, a wider spread than any difference between builds. The load is far
heavier than an operator's (nine page loads a minute), so a low under 40 KB here is not a station's.

## A cold load beside open pages

`cold_load.js` opens the app as a new phone does, with nothing cached, while other paired pages have it open:
two pages, each reloaded and left polling for 8 s before every cold load, then the cold load, counted failed
when any of its requests fails or the page throws. Run it with no other client on the station:

* `TOKEN_FILE=webapp/tools/.sidekick_token node tools/sidekick_load/cold_load.js <sidekick> 20 2`

The bar is none failed ([sidekick.md](../../docs/architecture/sidekick.md), **Tasks and cores**, a full server
closes only a quiet connection). On 2026-12-12 (sidekick `3c358f7`, from a laptop on the same WiFi) 10 of 10
failed: each lost one to four scripts to `ERR_CONNECTION_RESET` and the page never started. With the change
(`7afe963`, the same day) 0 of 20 failed beside 2 open pages, the slowest load 6,690 ms, a connection's first
try dropped while the listen queue was full, and retried; and 0 of 20 beside 3, the slowest 3,412 ms.

## A slow client

`slow_client.py` takes its reply slowly, as a phone in WiFi power save does: a small receive buffer, a
chunk every quarter second. Run it beside `probe.py` with no other client on the station:

* `python3 tools/sidekick_load/slow_client.py <sidekick> 60 /app.html 1024 0.25`
* `python3 tools/sidekick_load/probe.py <sidekick> 60 0.5 probe.log`

The bar ([sidekick.md](../../docs/architecture/sidekick.md), **Tasks and cores**) is the probe's reads under 500 ms throughout. On 2026-11-18 (sidekick `7c34a5a`, both run from
one computer on the same WiFi) the probe alone read in a median 48 ms (worst 623 ms, 46 reads); beside the
slow client all six of its reads timed out at 10 s, and the sidekick logged `SK slow GET /app.html 61181 ms`
and `SK httpd held over 30 s`. The slow client took 22,328 of the file's 53,055 bytes in 61 s: as long as it
takes something, nothing ends its send, and `httpd` serves no one else.

## Clients that never take their reply

`hold_client.py` asks and reads nothing: N connections at a time, each with a small receive buffer, held open
for HOLD seconds past the sidekick's 20 s send deadline. It shows what the sidekick does with a reply it had
to cut: each line ends `reset` (the sidekick dropped the connection and its bytes), `closed`, or `open` (the
sidekick still holds bytes for it). Run it beside the probe and the heap reader, with no other client on the
station:

* `python3 tools/sidekick_load/hold_client.py <sidekick> 180 12 /app.html 60`
* `python3 tools/sidekick_load/probe.py <sidekick> 300 0.5 probe.log log.txt`
* `python3 tools/sidekick_load/heap.py <sidekick> 5 heap.jsonl`

Read `heap.jsonl` for the lowest `sk_heap_free` and how long after the hold ends it is back at rest, the
probe for reads lost, and `log.txt` for `SK send cut` and `SK heap low`. The probe and the heap reader run two
minutes past the hold, to see the recovery.

It does not run the sidekick out of memory, and is not a test of that: the server's ten connections and its two
file senders bound what clients can make it hold, and running out took a transmit stall, below. On 2026-12-12
(sidekick `7afe963`, from a computer on the same network, the command above) the lowest free heap was 28,656
bytes from 81.6 KB at rest, the TCP slots read 16 in use with 15 held, and 14 replies were cut. The probe got no
answer for about 30 s of every minute while the connections were held, and its reads and the heap were back
within 5 s of the hold's end. Of each round's twelve connections one read `reset` and eleven `open`: a minute
on, the sidekick had still not let go of a reply it cut at 20 s.

## A transmit stall on demand

`tx_stall.py` asks the sidekick to drop everything it sends for a number of seconds (1 to 300), which is the
fault of 2026-12-10 and 2026-12-12 as lwIP sees it ([sidekick.md](../../docs/architecture/sidekick.md),
**Tasks and cores**, a transmit stall can be asked for). It needs the pairing token, as
`webapp/tools/install_app.py` does, and the web app loses the station for that long: say so to whoever is
operating. Start the probe and the heap reader first, as above, then:

* `python3 tools/sidekick_load/tx_stall.py <sidekick> 120 200`

The last number is a frame size: only frames longer than that are dropped, so handshakes and acknowledgements
still leave, connections go on opening, and each keeps a reply it cannot send. That is the one that piles
connections up. Without it every frame is dropped, no new connection can open, and little is held.

* `python3 tools/sidekick_load/tx_stall.py <sidekick> 60 1514 1024`

A fourth number also holds the heap down: for the stall's length the memory transmit buffers come from is
taken until that many bytes of it are free. With 1514 before it no frame is dropped, so what is left is the
shortage alone: a frame leaves only if the WiFi driver can find a buffer for it. The console reads
`SK heap held: <n> B taken, <n> B left`, and at the end `SK tx stall ended, <n> dropped, <n> B given back`.

Nothing can be read during a stall. Record the sidekick's console through it
(`python3 tools/p4_console.py <its port> console.jsonl`): its `alive` line every 5 s has the heap and the
connections by state. Afterwards `log.txt` has `SK tx stall ended, <n> frames dropped`, and the probe shows how
long after that its reads came back.

On 2026-12-12 (sidekick `b79029f` with this, two paired pages open in Chrome, the probe at 0.2 s, 120 s each):

| Stall | Free heap during it | TCP slots | Closed and holding (`fin`) | Replies cut | Back at rest |
|---|---|---|---|---|---|
| every frame | 42 KB, from 69 KB | 16 of 16, 8 open | 1 to 3 | 2 | n/a: see below |
| over 200 B | 27 to 35 KB, median 31 | 16 of 16 | median 7, most 9 | 10 | 72 KB in 22 s, 79 KB in 87 s |
| over 200 B, again | 25 to 30 KB, median 28 | 16 of 16 | median 7, most 10 | 10 | 69 KB in 10 s, 78 KB in 35 s |

The probe's reads came back within 2 s of each stall's end. Neither kind ran the heap out or outlasted its
stall: lwIP's 16 connections bound what a stall alone can hold. 78 s after the first stall ended, with none
asked for, the sidekick logged nothing for 6 s, then took a burst of the pages' and the probe's requests at
once and its lowest free heap fell to 4,660 bytes for a moment (`SK heap low 4660 free 55836`).

## A burst of received frames on demand

`rx_burst.py` sends the network a burst of multicast packets from the workstation and prints the sidekick's
free heap, its lowest since start and its failed allocations after each
([sidekick.md](../../docs/architecture/sidekick.md), **Tasks and cores**, what the WiFi driver may hold). It
writes nothing to the sidekick and needs no token. The lowest only ever falls, so restart the sidekick first
if an earlier test has already set it.

* `python3 tools/sidekick_load/rx_burst.py <sidekick> 40 1400 3`

Forty packets pass in under half a second and test the driver's receive buffers alone. A hundred or more also
fill the 2.4 GHz channel for a second or longer, which is a stall as well as a burst: say so to whoever is
operating.

## Overnight

`overnight.sh` is a practical worst case for hours: two app pages left open and reloaded every 5 minutes,
`slow_client.py` for a minute every 10, `probe.py` every 2 s and `heap.py` every 5 s. The probe also keeps
every log line in the ring, the sidekick's (`SK ...`) and the main board's (audio lost, stalls; each slot's timing is on its console, `tools/p4_console.py`), and
notes any events it missed (`GAP`). Nothing is written to the station. Leave the radio decoding a busy band.

    CHROME=/usr/bin/google-chrome tools/sidekick_load/overnight.sh http://192.168.50.128 10 /tmp/overnight

Keep the computer awake for the run, for example under `systemd-inhibit` on Linux or `caffeinate` on macOS.

**Run 1** (2026-11-18, 04:17 to 11:57 UTC, sidekick `10c7635-dirty`: the sender pool, files on at most two
senders; 40 m with FT4 decoded). No leak and no fragmentation: the median free heap held at 87.4 to 87.8 KB
every hour and the median largest block at 40,960 bytes. But short dips took the free heap to **392 bytes**,
with every TCP slot in use, and in three hours about 100 events reads an hour took over 500 ms, the worst
13.7 s, and 21 failed. The pages had piled up events reads (four with one `since` out at once), and each
connection holds up to its send buffer unacknowledged. That led to the app's polls one at a time and the
2,880-byte send buffer ([sidekick.md](../../docs/architecture/sidekick.md), **Tasks and cores**).

**Run 2** (2026-11-18, 12:08 to 22:08 UTC, the same pool with the app's polls one at a time and lwIP's send
buffer at 2,880 bytes; 20 m, busier than run 1's night, about 23 FT8 messages a slot; the maintainer
operating from a phone 12:20 to 13:55). The heap's low since boot was **17,400 bytes**, against run 1's 392,
and held there for the last six hours; the median free heap again held at about 87.5 KB and the largest block
never fell below 28,672 bytes, against 1,408. Events reads: median 58 ms, 99th percentile 744 ms against
4,013, worst 6.0 s against 13.7 s, 32 an hour over 500 ms against 43. The 51 that failed came in outages of
the sidekick's WiFi link, each with the heap reader failing in the same second and nothing in the sidekick's
log: one of 2 minutes at 20:43 UTC, too long for the ring to keep its own `SK wifi` lines, and one at 14:40
(`SK wifi lost: … (4)`, back after 5.6 s). Its link was slower than the router's all day, idle as well:
pings averaged 38 ms against 15. A page reload's median was 687 ms over that link.

**On the AP** (2026-11-18, sidekick in AP mode at `192.168.4.1`, the computer joined to it and on Ethernet for
everything else). `TOKEN_FILE=webapp/tools/.sidekick_token` pairs the pages, as an operator's phone is, and
`PAGES` sets how many: with `PAGES=6` the sidekick's web server ran out of room in its own work queue during page
loads (14 `ctrl socket queue full` and 8 `error accepting new connection` console lines in 24 minutes), which led to
`CONFIG_LWIP_UDP_RECVMBOX_SIZE=16`; at 16 the same load logged neither in 58 minutes, with events reads at a median of
19 ms and a p99 of 112 ms outside the client's own outages. The sidekick's USB console shows these lines and each
device joining or leaving the AP, which the event ring does not keep. A laptop with a Qualcomm WCN6855 (`ath11k`)
left the AP every 30 s under this load at 20 and at 40 MHz, on either firmware; a test client without it measures
the sidekick more cleanly.
