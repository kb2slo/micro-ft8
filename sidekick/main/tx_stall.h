#pragma once

// tx_stall.h -- the sidekick's transmit stall, on demand, for the bench (docs/architecture/sidekick.md, Tasks
// and cores; tools/sidekick_load/README.md, A transmit stall on demand).
//
// The fault it stands in for: requests reach the sidekick and nothing it sends leaves, ARP answers included,
// while it stays on its network (2026-12-10, 2026-12-12). That arrives by itself once in hours, which no test
// can wait for. Here every frame lwIP hands the network interface is dropped for a number of seconds, as if
// sent, and receiving goes on. With `over`, only frames longer than that are dropped: the same fault as the
// heap makes it, when no block is left for a full frame's transmit buffer and small frames still go, so
// connections go on opening and each keeps a reply it cannot send (2026-12-12, 22:11 UTC). What it does not do: the WiFi driver's own frames (keepalives, a key exchange)
// still leave, so the access point does not drop the sidekick as it did on 2026-12-12, and the driver queues
// nothing, so the memory its queue held in the real fault is not held here.
//
// In every build, behind the pairing token: it takes the web app away from every phone for as long as it runs,
// and nothing else. The main board, the radio and a QSO under way carry on, as they do in the real fault.

#include "esp_err.h"
#include "esp_http_server.h"

// The longest stall one request can ask for. Only a restart ends one sooner: a request to end it could not
// be answered, nor its connection opened.
#define TX_STALL_MAX_S 300
// The longest frame `over` can name: a full one, so 1514 drops nothing.
#define TX_STALL_OVER_MAX 1514

// POST /api/debug/tx-stall?s=<seconds>[&over=<bytes>][&leave=<bytes>] (pairing required), s 1 to
// TX_STALL_MAX_S: a stall of that long, starting a second or two after the reply, so the reply leaves. `over`,
// 0 to TX_STALL_OVER_MAX and 0 when absent: frames up to that long, link header included, still leave (a
// handshake's are under 80 bytes, an ARP answer's 42). `leave`, when not 0: for those seconds the heap a
// transmit buffer comes from (internal, DMA-capable) is also taken until only that many bytes of it are free,
// and kept there, which is the shortage itself and not its effect; with `over` at TX_STALL_OVER_MAX nothing is
// dropped and the shortage is all there is.
esp_err_t tx_stall_register(httpd_handle_t server);

// From the main loop, once a second: starts and ends the stall, and writes `SK tx stall <n> s` (with
// `, frames over <n> B` when asked), `SK heap held: <n> B taken, <n> B left` and `SK tx stall ended, <n> frames
// dropped` (or `<n> dropped, <n> B given back`) into the event ring and the console, so a bench log cannot pass
// one off as the real fault.
void tx_stall_tick(void);
