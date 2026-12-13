#pragma once

// mem_relief.h -- what the sidekick lets go of when an allocation fails (docs/architecture/sidekick.md, Tasks
// and cores).
//
// lwIP keeps a reply's bytes until the client acknowledges them, a closed connection's included, for as long
// as it keeps retransmitting: 12 times, backing off, which is many minutes. With no memory left nothing can be
// sent, so nothing is acknowledged and none of it comes back: on 2026-12-12 seven closed connections and
// eight open ones held the heap at a few hundred bytes for 56 minutes. So while allocations are failing, the
// connections that are closed, still hold bytes and have already retransmitted are reset, which frees them
// at once. A connection whose socket is still open is left to its reply's send deadline (http_worker.h), and
// one whose last bytes are on their way to a client that is answering has not retransmitted.
//
// Dependency-free, so host_mock pins it without an ESP-IDF build.

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// One of lwIP's TCP connections.
typedef struct {
    bool    closing;   // FIN_WAIT_1, FIN_WAIT_2, CLOSING or LAST_ACK: our side has closed
    bool    owned;     // a socket still holds it
    bool    has_data;  // it holds bytes, or its FIN, not yet sent or not yet acknowledged
    uint8_t retries;   // retransmissions since its client last acknowledged anything
} mem_relief_conn_t;

// Whether `c` is reset while allocations are failing.
bool mem_relief_sheds(const mem_relief_conn_t *c);

// Samples without a failed allocation that end an episode: the next failure is then reported again.
#define MEM_RELIEF_QUIET_SAMPLES 10u

// The failed allocations, sampled once a second. Zeroed to start.
typedef struct {
    uint32_t seen;  // the count at the last sample
    uint32_t left;  // samples the episode under way still lasts if none has a failure; 0 when none is under way
} mem_relief_t;

// A sample: `fails` is the failed allocations since boot (a count that may wrap). Returns how many are new
// since the last sample, which is when connections are shed. `*began` is true when they start an episode, none
// having failed in the MEM_RELIEF_QUIET_SAMPLES samples before, which is when a line is logged: failures a
// few seconds apart are one episode and one line.
uint32_t mem_relief_sample(mem_relief_t *m, uint32_t fails, bool *began);

#ifdef __cplusplus
}
#endif
