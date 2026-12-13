// net_watch.c -- see net_watch.h.
#include "net_watch.h"

net_watch_act_t net_watch_step(net_watch_t *w, const net_watch_in_t *in)
{
    if (!in->station) {
        *w = (net_watch_t){ 0 };
        return NET_WATCH_NONE;
    }
    if (in->replied) {
        w->armed = true;
        w->rejoined = false;
        w->quiet_s = 0;
        return NET_WATCH_NONE;
    }
    if (!w->armed || in->busy) {
        w->quiet_s = 0;
        w->rejoined = false;
        return NET_WATCH_NONE;
    }
    if (w->rejoined) {
        // Online or not: a join that cannot complete is as much the fault as one that completes and is deaf.
        if (++w->quiet_s >= NET_WATCH_RESTART_S) {
            *w = (net_watch_t){ 0 };
            return NET_WATCH_RESTART;
        }
        return NET_WATCH_NONE;
    }
    if (!in->online) {
        // A link that is down is the join's to bring back, and it says so itself.
        w->quiet_s = 0;
        return NET_WATCH_NONE;
    }
    if (++w->quiet_s >= NET_WATCH_REJOIN_S) {
        w->rejoined = true;
        w->quiet_s = 0;
        return NET_WATCH_REJOIN;
    }
    return NET_WATCH_NONE;
}
