// The sidekick's transmit stall, on demand (tx_stall.h). lwIP's interfaces may only be touched on its own
// thread, and this build has no core locking, so the swap is a tcpip_api_call(), as net_health.c's walk is.

#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "lwip/netif.h"
#include "lwip/priv/tcpip_priv.h"
#include "lwip/tcpip.h"

#include "host_link.h"
#include "pairing_http.h"
#include "pairing_http_cap.h"
#include "tx_stall.h"

static const char *TAG = "tx_stall";

#define STR_(x) #x
#define STR(x) STR_(x)

// Ticks between a request and the stall it asks for, so the request's own reply leaves first.
#define LEAD_TICKS 1

// A request, from the web server's task to the main loop.
typedef struct {
    bool     set;
    uint32_t s;
    uint32_t over;
    uint32_t leave;
} ask_t;
static portMUX_TYPE s_ask_mux = portMUX_INITIALIZER_UNLOCKED;
static ask_t        s_ask;

// The main loop's.
static bool     s_on;
static uint32_t s_left;  // seconds of stall still to run, started or not
static uint32_t s_lead;
static ask_t    s_now;   // what the stall to start, or under way, was asked with

// The heap held for `leave`: blocks of HOLD_CHUNK in a list, of the memory a transmit buffer needs.
#define HOLD_CHUNK 512
#define HOLD_CAPS  (MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL)
typedef struct hold {
    struct hold *next;
} hold_t;
static hold_t  *s_held;
static uint32_t s_held_bytes;

// Takes heap until `leave` bytes of it are free, and again each second of the stall, since what others free
// in that time would end the shortage the test is of. It stops short of asking for a block the heap cannot
// give, so it adds no failed allocation of its own to the count.
static void hold_take(uint32_t leave)
{
    while (heap_caps_get_free_size(HOLD_CAPS) > leave + HOLD_CHUNK &&
           heap_caps_get_largest_free_block(HOLD_CAPS) >= 2 * HOLD_CHUNK) {
        hold_t *h = heap_caps_malloc(HOLD_CHUNK, HOLD_CAPS);
        if (!h) {
            return;
        }
        h->next = s_held;
        s_held = h;
        s_held_bytes += HOLD_CHUNK;
    }
}

static void hold_release(void)
{
    while (s_held) {
        hold_t *next = s_held->next;
        heap_caps_free(s_held);
        s_held = next;
    }
    s_held_bytes = 0;
}

// lwIP's thread's: the interface whose output is swapped, its own output, and the frames dropped this stall.
static struct netif       *s_netif;
static netif_linkoutput_fn s_real;
static uint32_t            s_dropped;
static uint32_t            s_over;  // frames of up to this many bytes still leave

typedef struct {
    struct tcpip_api_call_data call;  // first: lwIP hands back this pointer
    uint32_t over;
} start_call_t;

// In place of the interface's own output: lwIP is told the frame went, and keeps the buffer, as it would. A
// frame no longer than `s_over` leaves as ever, which is the fault as the heap makes it: with no block left
// for a full frame's transmit buffer, handshakes and acknowledgements still go and data does not, so
// connections go on opening and each holds a reply it cannot send.
static err_t drop_output(struct netif *netif, struct pbuf *p)
{
    if (p->tot_len <= s_over) {
        return s_real(netif, p);
    }
    s_dropped++;
    return ERR_OK;
}

// Every IP packet and ARP frame leaves through the interface's linkoutput, so this one swap stops them all.
// The default interface is the one clients are on: the station's, or the sidekick's own access point.
static err_t start_on_lwip(struct tcpip_api_call_data *call)
{
    struct netif *n = netif_default;
    if (!n || !n->linkoutput || s_netif) {
        return ERR_IF;
    }
    s_netif = n;
    s_real = n->linkoutput;
    s_dropped = 0;
    s_over = ((start_call_t *)call)->over;
    n->linkoutput = drop_output;
    return ERR_OK;
}

// WiFi stopping and starting sets the interface up again with its own output, which ends a stall early: put
// ours back only where it still is.
static err_t stop_on_lwip(struct tcpip_api_call_data *call)
{
    (void)call;
    struct netif *n;
    NETIF_FOREACH(n) {
        if (n == s_netif && n->linkoutput == drop_output) {
            n->linkoutput = s_real;
        }
    }
    s_netif = NULL;
    return ERR_OK;
}

static void note(const char *line)
{
    ESP_LOGW(TAG, "%s", line);
    host_link_log(line);
}

static void stop(void)
{
    struct tcpip_api_call_data call;
    memset(&call, 0, sizeof(call));
    tcpip_api_call(stop_on_lwip, &call);
    const uint32_t held = s_held_bytes;
    hold_release();
    s_on = false;
    s_left = 0;
    char line[64];
    if (held) {
        snprintf(line, sizeof(line), "SK tx stall ended, %" PRIu32 " dropped, %" PRIu32 " B given back", s_dropped, held);
    } else {
        snprintf(line, sizeof(line), "SK tx stall ended, %" PRIu32 " frames dropped", s_dropped);
    }
    note(line);
}

void tx_stall_tick(void)
{
    taskENTER_CRITICAL(&s_ask_mux);
    const ask_t ask = s_ask;
    s_ask.set = false;
    taskEXIT_CRITICAL(&s_ask_mux);
    if (ask.set && !s_on) {
        s_now = ask;
        s_left = ask.s;
        s_lead = LEAD_TICKS;
        return;
    }
    if (s_on) {
        if (--s_left == 0) {
            stop();
        } else if (s_now.leave) {
            hold_take(s_now.leave);
        }
        return;
    }
    if (s_left == 0) {
        return;
    }
    if (s_lead > 0) {
        s_lead--;
        return;
    }
    start_call_t start;
    memset(&start, 0, sizeof(start));
    start.over = s_now.over;
    if (tcpip_api_call(start_on_lwip, &start.call) != ERR_OK) {
        s_left = 0;
        note("SK tx stall: no network to stall");
        return;
    }
    s_on = true;
    char line[64];
    if (s_now.over) {
        snprintf(line, sizeof(line), "SK tx stall %" PRIu32 " s, frames over %" PRIu32 " B", s_left, s_now.over);
    } else {
        snprintf(line, sizeof(line), "SK tx stall %" PRIu32 " s", s_left);
    }
    note(line);
    if (s_now.leave) {
        hold_take(s_now.leave);
        snprintf(line, sizeof(line), "SK heap held: %" PRIu32 " B taken, %u B left", s_held_bytes,
                 (unsigned)heap_caps_get_free_size(HOLD_CAPS));
        note(line);
    }
}

// A query's whole number, `absent` if the key is not there, -1 if its value is not one.
static long number(const char *query, const char *key, long absent)
{
    char val[10];
    if (httpd_query_key_value(query, key, val, sizeof(val)) != ESP_OK) {
        return absent;
    }
    char *end = NULL;
    const long n = strtol(val, &end, 10);
    return (val[0] && !*end) ? n : -1;
}

static esp_err_t post_stall(httpd_req_t *req)
{
    char query[64];
    const bool has_query = httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK;
    const long s = has_query ? number(query, "s", 0) : 0;
    const long over = has_query ? number(query, "over", 0) : 0;
    const long leave = has_query ? number(query, "leave", 0) : 0;
    httpd_resp_set_type(req, "application/json");
    if (s < 1 || s > TX_STALL_MAX_S || over < 0 || over > TX_STALL_OVER_MAX || leave < 0) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"why\":\"s is 1 to " STR(TX_STALL_MAX_S) ", over 0 to "
                                        STR(TX_STALL_OVER_MAX) ", leave 0 or more\"}");
    }
    taskENTER_CRITICAL(&s_ask_mux);
    s_ask = (ask_t){ .set = true, .s = (uint32_t)s, .over = (uint32_t)over, .leave = (uint32_t)leave };
    taskEXIT_CRITICAL(&s_ask_mux);
    char body[64];
    snprintf(body, sizeof(body), "{\"ok\":true,\"s\":%ld,\"over\":%ld,\"leave\":%ld}", s, over, leave);
    return httpd_resp_sendstr(req, body);
}

esp_err_t tx_stall_register(httpd_handle_t server)
{
    if (!server) {
        return ESP_ERR_INVALID_ARG;
    }
    static const httpd_uri_t stall = {
        .uri = "/api/debug/tx-stall", .method = HTTP_POST, .handler = post_stall,
    };
    _Static_assert(PAIRING_ROUTES_TX_STALL == 1, "tx_stall route count");
    return pairing_http_register(server, &stall, PAIRING_REQUIRED);
}
