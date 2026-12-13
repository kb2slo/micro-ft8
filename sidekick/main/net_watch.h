#pragma once
// net_watch.h -- when the sidekick decides that nothing it sends is leaving, and what it does about it
// (docs/architecture/sidekick.md, Tasks and cores). The fault it is for reads `wifi=up` throughout: requests
// arrive and no reply leaves, so the only evidence is an answer that stops coming. The gateway is asked
// every few seconds (gw_probe.c); this is the decision alone, with no clock and no network in it, so the
// host tests it.
#ifdef __cplusplus
extern "C" {
#endif
#include <stdbool.h>
#include <stdint.h>

// The gateway quiet this long, having answered before: leave the access point and join again.
#define NET_WATCH_REJOIN_S 30
// And still quiet this long after that: restart. Under the 46 s the join's own 20 tries take, after which a
// network that cannot be joined puts the sidekick on its own access point (wifi_prov.c).
#define NET_WATCH_RESTART_S 30

typedef enum {
    NET_WATCH_NONE,
    NET_WATCH_REJOIN,
    NET_WATCH_RESTART,
} net_watch_act_t;

typedef struct {
    bool     armed;     // the gateway has answered since the start, or since the last restart of the watch
    bool     rejoined;  // a rejoin was asked for and no answer has come since
    uint32_t quiet_s;   // seconds since the gateway's last answer; since the rejoin, once rejoined
} net_watch_t;

typedef struct {
    bool station;  // set up to join a network: false on the sidekick's own access point
    bool online;   // joined, with an address
    bool busy;     // a firmware update is running or on trial: a restart would cut it or roll it back
    bool replied;  // the gateway answered since the last step
} net_watch_in_t;

// Once a second. A gateway that has never answered is never acted on: some do not answer a ping, and a
// restart that did not bring an answer must not lead to another.
net_watch_act_t net_watch_step(net_watch_t *w, const net_watch_in_t *in);

#ifdef __cplusplus
}
#endif
