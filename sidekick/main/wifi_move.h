#pragma once

// wifi_move.h -- when a sidekick joined to a weak access point looks for a stronger one of the same network,
// with no ESP-IDF in it (docs/architecture/sidekick.md (The access point)). Host-tested (host_test_wifi_move).
//
// Not roaming: a station that sits still needs one correcting move, after a join that landed on a far node
// because the near one did not answer. Nothing here runs while the link is good, so a sidekick on a single
// access point, or at a usable signal, never scans.

#include <stdbool.h>
#include <stdint.h>

// Below this the link loses pings by the burst (-87 dBm, 2026-12-10); at -68 it does not.
#define WIFI_MOVE_WEAK_DBM (-80)
// How much stronger another access point must be to be worth the two seconds a move takes offline.
#define WIFI_MOVE_GAIN_DB 15
// Seconds on a weak link before the first look. A look is a scan, which takes the radio off its channel for
// about three seconds, and a move is a disconnect, five more.
#define WIFI_MOVE_CHECK_S 600
// Each look that leaves the link weak doubles the wait before the next, to this many doublings (10.7 hours).
// A stronger access point that does not answer a join is found again by every look, and left for by every
// one: on the bench a node heard at -63 dBm answered no association, and the sidekick, back on the far one
// at -81 dBm five seconds later, did the same every ten minutes (2026-12-23).
#define WIFI_MOVE_DOUBLINGS 6

typedef struct {
    uint32_t weak_s;  // seconds joined and weak since the last look
    uint32_t good_s;  // seconds at a usable signal in a row
    uint8_t  looks;   // looks since the link was last usable for WIFI_MOVE_CHECK_S on end, to WIFI_MOVE_DOUBLINGS
} wifi_move_t;

// Seconds of a weak link before the next look, after `looks` that left it weak.
static inline uint32_t wifi_move_wait_s(uint8_t looks)
{
    return (uint32_t)WIFI_MOVE_CHECK_S << (looks < WIFI_MOVE_DOUBLINGS ? looks : WIFI_MOVE_DOUBLINGS);
}

// Once a second. True when it is time to look: joined, and weak for wifi_move_wait_s() seconds in all since
// the last look. A second at a usable signal neither counts nor clears the count; WIFI_MOVE_CHECK_S of them
// on end mean the link is no longer weak, and the next look comes as soon as the first did. Losing the
// network clears the count of seconds, and not of looks: a move is itself a loss.
static inline bool wifi_move_tick(wifi_move_t *m, bool joined, int rssi_dbm)
{
    if (!joined) {
        m->weak_s = 0;
        return false;
    }
    if (rssi_dbm >= WIFI_MOVE_WEAK_DBM) {
        if (m->good_s < WIFI_MOVE_CHECK_S && ++m->good_s == WIFI_MOVE_CHECK_S) {
            m->looks = 0;
        }
        return false;
    }
    m->good_s = 0;
    if (++m->weak_s < wifi_move_wait_s(m->looks)) {
        return false;
    }
    m->weak_s = 0;
    if (m->looks < WIFI_MOVE_DOUBLINGS) {
        m->looks++;
    }
    return true;
}

// Whether another access point of the network, heard at other_dbm, is worth leaving the joined one for.
static inline bool wifi_move_better(int joined_dbm, int other_dbm)
{
    return other_dbm >= joined_dbm + WIFI_MOVE_GAIN_DB;
}
