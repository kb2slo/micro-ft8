// The sidekick's TCP connections, sampled (net_health.h). lwIP's connection lists may only be walked on its own
// thread, and this build has no core locking, so the walk is a tcpip_api_call(): the caller waits the few
// microseconds lwIP's thread takes to count at most CONFIG_LWIP_MAX_ACTIVE_TCP entries.

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "lwip/priv/tcp_priv.h"
#include "lwip/priv/tcpip_priv.h"
#include "lwip/tcp.h"
#include "lwip/tcpip.h"

#include "host_link.h"
#include "mem_relief.h"
#include "net_health.h"
#include "porta_proto.h"

typedef struct {
    struct tcpip_api_call_data call;  // first: lwIP hands back this pointer
    net_tcp_t t;
} count_call_t;

static net_tcp_t s_last;
static uint32_t  s_held_peak;
static uint32_t  s_backlog_peak;
static bool      s_full_logged;

static err_t count_on_lwip(struct tcpip_api_call_data *call)
{
    net_tcp_t *t = &((count_call_t *)call)->t;
    for (struct tcp_pcb *p = tcp_active_pcbs; p; p = p->next) {
        t->used++;
        if (p->state == SYN_RCVD || p->state == SYN_SENT) {
            t->syn++;
        } else if (p->state == ESTABLISHED) {
            t->est++;
        } else if (p->state == CLOSE_WAIT) {
            t->cw++;
        } else {
            t->fin++;  // FIN_WAIT_1, FIN_WAIT_2, CLOSING, LAST_ACK: ESP's tcp_alloc() takes these back
        }
    }
    for (struct tcp_pcb *p = tcp_tw_pcbs; p; p = p->next) {
        t->used++;
        t->tw++;
    }
    uint32_t bound = 0;
    for (struct tcp_pcb *p = tcp_bound_pcbs; p; p = p->next) {
        t->used++;
        bound++;
    }
    t->held = t->syn + t->est + t->cw + bound;
#if TCP_LISTEN_BACKLOG
    for (struct tcp_pcb_listen *l = tcp_listen_pcbs.listen_pcbs; l; l = l->next) {
        if (l->accepts_pending >= t->backlog) {
            t->backlog = l->accepts_pending;
            t->backlog_of = l->backlog;
        }
    }
#endif
    return ERR_OK;
}

void net_health_sample(void)
{
    count_call_t c;
    memset(&c, 0, sizeof(c));
    if (tcpip_api_call(count_on_lwip, &c.call) != ERR_OK) {
        return;
    }
    c.t.max = MEMP_NUM_TCP_PCB;
    s_last = c.t;
    if (c.t.held > s_held_peak) {
        s_held_peak = c.t.held;
    }
    if (c.t.backlog > s_backlog_peak) {
        s_backlog_peak = c.t.backlog;
    }
    // Either one is a new connection's SYN dropped unanswered (tcp_alloc() can then take back only an active
    // connection of lower priority): say so where /api/events and the app's log show it, once per episode.
    const bool full = c.t.held >= c.t.max || (c.t.backlog_of && c.t.backlog >= c.t.backlog_of);
    if (full && !s_full_logged) {
        char line[PORTA_EVENT_TEXT_MAX + 1];
        snprintf(line, sizeof(line), "SK tcp full held=%lu/%lu syn=%lu est=%lu cw=%lu bk=%lu/%lu",
                 (unsigned long)c.t.held, (unsigned long)c.t.max, (unsigned long)c.t.syn,
                 (unsigned long)c.t.est, (unsigned long)c.t.cw, (unsigned long)c.t.backlog,
                 (unsigned long)c.t.backlog_of);
        host_link_log(line);
    }
    s_full_logged = full;
}

typedef struct {
    struct tcpip_api_call_data call;  // first: lwIP hands back this pointer
    uint32_t shed;
} shed_call_t;

static uint32_t s_shed_total;

static err_t shed_on_lwip(struct tcpip_api_call_data *call)
{
    shed_call_t *s = (shed_call_t *)call;
    struct tcp_pcb *next;
    for (struct tcp_pcb *p = tcp_active_pcbs; p; p = next) {
        next = p->next;  // tcp_abort() frees p
        const mem_relief_conn_t c = {
            .closing = p->state == FIN_WAIT_1 || p->state == FIN_WAIT_2 || p->state == CLOSING || p->state == LAST_ACK,
            // A socket closing its connection clears the argument lwIP hands its callbacks
            // (lwip_netconn_do_close_internal()): none left means no socket holds it.
            .owned = p->callback_arg != NULL,
            .has_data = p->unsent != NULL || p->unacked != NULL,
            .retries = p->nrtx,
        };
        if (mem_relief_sheds(&c)) {
            // With a reset, so a client still there learns its reply is not coming. The reset is a segment
            // itself, and is simply not sent if there is no memory for it.
            tcp_abort(p);
            s->shed++;
        }
    }
    return ERR_OK;
}

uint32_t net_health_shed(void)
{
    shed_call_t s;
    memset(&s, 0, sizeof(s));
    if (tcpip_api_call(shed_on_lwip, &s.call) != ERR_OK) {
        return 0;
    }
    s_shed_total += s.shed;
    return s.shed;
}

uint32_t net_health_shed_total(void)
{
    return s_shed_total;
}

net_tcp_t net_health_last(void)
{
    return s_last;
}

uint32_t net_health_held_peak(void)
{
    return s_held_peak;
}

uint32_t net_health_backlog_peak(void)
{
    return s_backlog_peak;
}

void net_health_str(char *out, size_t cap)
{
    const net_tcp_t t = s_last;
    snprintf(out, cap, "tcp=%lu/%lu held=%lu syn=%lu est=%lu cw=%lu fin=%lu tw=%lu bk=%lu/%lu peak=%lu/%lu",
             (unsigned long)t.used, (unsigned long)t.max, (unsigned long)t.held, (unsigned long)t.syn,
             (unsigned long)t.est, (unsigned long)t.cw, (unsigned long)t.fin, (unsigned long)t.tw,
             (unsigned long)t.backlog, (unsigned long)t.backlog_of, (unsigned long)s_held_peak,
             (unsigned long)s_backlog_peak);
}
