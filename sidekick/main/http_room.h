#pragma once

// http_room.h -- which connection the web server closes to make room for a new one (docs/architecture/sidekick.md,
// Tasks and cores).
//
// The server holds HTTP_OPEN_SOCKETS connections (http_worker.h), and a browser keeps the ones it opened alive
// for minutes, so a full server must close one before it can take a new page's. esp_http_server's own purge
// (lru_purge_enable) closes the connection asked least recently, which is the one a page is loading on: an open
// page polls every connection it holds each second, so a new page's are the oldest a second later. Closed
// that soon, its reply's last bytes may still be unacknowledged, or its next request unread, and lwIP ends it
// with a reset the browser sees as a failed script. So only a connection that has been quiet for
// HTTP_ROOM_IDLE_MS, nothing asked and nothing sent, is closed, the quietest first; with none that quiet, the new
// connection waits in the listen queue.
//
// Dependency-free, so host_mock pins it without an ESP-IDF build.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// How long a connection must have been quiet to be closed for another: past a reply's acknowledgement on a
// slow WiFi link (a second's stall once a minute is seen on the bench, sidekick.md), short enough that a page
// waiting for room waits little.
#define HTTP_ROOM_IDLE_MS 2000u

typedef struct {
    bool     busy;     // a request is being answered on it
    uint32_t last_ms;  // when it last received or sent, or opened (a millisecond clock that may wrap)
} http_room_conn_t;

// The index in `c` of the connection to close at `now_ms`: the one quiet longest, not busy, of those quiet for at
// least `idle_ms`. `*found` is false, and the index meaningless, when there is none.
size_t http_room_pick(const http_room_conn_t *c, size_t n, uint32_t now_ms, uint32_t idle_ms, bool *found);

#ifdef __cplusplus
}
#endif
