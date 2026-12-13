#pragma once
// gw_probe.h -- asks the gateway whether what the sidekick sends still leaves, and acts when it stops
// answering (net_watch.h; docs/architecture/sidekick.md, Tasks and cores). An ICMP echo every 5 s from
// lwIP's own thread, with no socket and no task of its own.
#include <stddef.h>
#include <stdint.h>

// At start, before the main loop: says in the event ring if the last restart was this watch's.
void gw_probe_init(void);
// From the main loop, once a second.
void gw_probe_tick(void);
// `gw=<s since the gateway's last answer, or - if it has never answered> rejoin=<n> selfrst=<n>`, for the
// alive line.
void gw_probe_str(char *out, size_t cap);
// Seconds since the gateway last answered, -1 if never; rejoins asked for since boot; restarts by this watch
// since power on.
int32_t  gw_probe_quiet_s(void);
uint32_t gw_probe_rejoins(void);
uint32_t gw_probe_restarts(void);
