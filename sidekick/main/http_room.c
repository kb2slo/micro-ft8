// Which connection the web server closes to make room (http_room.h).

#include "http_room.h"

size_t http_room_pick(const http_room_conn_t *c, size_t n, uint32_t now_ms, uint32_t idle_ms, bool *found)
{
    size_t   pick = 0;
    uint32_t quietest = 0;
    *found = false;
    for (size_t i = 0; i < n; ++i) {
        if (c[i].busy) {
            continue;
        }
        // Unsigned, so a clock that wrapped since still counts forward.
        const uint32_t quiet = now_ms - c[i].last_ms;
        if (quiet >= idle_ms && (!*found || quiet > quietest)) {
            pick = i;
            quietest = quiet;
            *found = true;
        }
    }
    return pick;
}
