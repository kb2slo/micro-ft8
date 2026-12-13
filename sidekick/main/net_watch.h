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

// Every gateway probe unanswered for this long, having been answered before: leave the access point and join
// again.
#define NET_WATCH_REJOIN_S 30
// And not one answer this long after that: restart. Under the 46 s the join's own 20 tries take, after which
// a network that cannot be joined puts the sidekick on its own access point (wifi_prov.c).
#define NET_WATCH_RESTART_S 30
// The fault is seldom a full stop: on 2026-12-13 one probe in eight was answered for 25 minutes, and any
// answer would have started the count above again. So the last NET_WATCH_WINDOW probes are judged too, a
// minute of them: with NET_WATCH_FEW or fewer answered, the link is as good as gone. A link losing one frame
// in three answers eight of twelve.
#define NET_WATCH_WINDOW 12
#define NET_WATCH_FEW    2
// A rejoin that did not cure it shows as either verdict again within this long: then a restart, at once.
#define NET_WATCH_AGAIN_S 300
// But not in the first half hour up, where it would be a restart every few minutes on a link that is only
// very bad: the fault has come after hours up, never minutes. Then a rejoin is all it gets, at most one each
// NET_WATCH_AGAIN_S, and the restart only by the first rule, a rejoin that brought no answer at all.
#define NET_WATCH_SETTLE_S 1800

typedef enum {
    NET_WATCH_NONE,
    NET_WATCH_REJOIN,
    NET_WATCH_RESTART,
} net_watch_act_t;

typedef struct {
    bool     armed;       // the gateway has answered since the start, or since the watch last began again
    bool     rejoined;    // a rejoin was asked for and no answer has come since
    uint32_t quiet_s;     // seconds since the gateway's last answer; since the rejoin, once rejoined
    uint32_t since_s;     // seconds since the last rejoin, 0 for none within NET_WATCH_AGAIN_S
    bool     open;        // a probe is out and its answer still counts for it
    bool     got;         // and it has been answered
    uint16_t answered;    // the last probes' outcomes, newest in bit 0, a set bit for an answer
    uint8_t  judged;      // how many of them, at most NET_WATCH_WINDOW
} net_watch_t;

typedef struct {
    bool     station;   // set up to join a network: false on the sidekick's own access point
    bool     online;    // joined, with an address
    bool     busy;      // a firmware update is running or on trial: a restart would cut it or roll it back
    bool     probed;    // a probe was sent in this step
    bool     replied;   // the gateway answered since the last step
    uint32_t uptime_s;  // since this start
} net_watch_in_t;

// Once a second. A gateway that has never answered is never acted on: some do not answer a ping, and a
// restart that did not bring an answer must not lead to another.
net_watch_act_t net_watch_step(net_watch_t *w, const net_watch_in_t *in);

#ifdef __cplusplus
}
#endif
