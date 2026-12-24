#include "esp_heap_caps.h"
#include "host_link.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <string.h>

#include "driver/uart.h"
#include "esp_log.h"
#include "esp_random.h"
#include "event_state.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "http_worker.h"
#include "listen_ring.h"
#include "mem_watch.h"
#include "url_query.h"
#include "gw_probe.h"
#include "net_health.h"
#include "pairing_http.h"
#include "pairing_http_cap.h"
#include "porta_proto.h"
#include "app_serve.h"
#include "web_page.h"
#include "wifi_prov.h"

#define PORTA_UART UART_NUM_1

static const char *TAG = "host";

// Copy a frame onto the Port A UART without blocking the httpd task forever.
// If the main board is unplugged or not draining RX, uart_write_bytes() can stall
// indefinitely once the TX ring fills — that hung GET /api/config with no body.
static SemaphoreHandle_t s_tx_lock;

static bool porta_send_unlocked(const uint8_t *frame, size_t n);

// One frame at a time: the httpd task and the firmware-update task both send, and a frame that
// had to be written in pieces must not have another's bytes land between them.
static bool porta_send(const uint8_t *frame, size_t n)
{
    if (s_tx_lock) {
        xSemaphoreTake(s_tx_lock, portMAX_DELAY);
    }
    const bool ok = porta_send_unlocked(frame, n);
    if (s_tx_lock) {
        xSemaphoreGive(s_tx_lock);
    }
    return ok;
}

static bool porta_send_unlocked(const uint8_t *frame, size_t n)
{
    if (!frame || n == 0) {
        return false;
    }
    const TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(300);
    size_t sent = 0;
    while (sent < n) {
        size_t free_sz = 0;
        if (uart_get_tx_buffer_free_size(PORTA_UART, &free_sz) != ESP_OK) {
            ESP_LOGW(TAG, "porta TX: free-size query failed");
            return false;
        }
        if (free_sz == 0) {
            if (xTaskGetTickCount() >= deadline) {
                ESP_LOGW(TAG, "porta TX: ring full (host not draining?)");
                return false;
            }
            vTaskDelay(pdMS_TO_TICKS(5));
            continue;
        }
        size_t chunk = n - sent;
        if (chunk > free_sz) {
            chunk = free_sz;
        }
        const int w = uart_write_bytes(PORTA_UART, (const char *)(frame + sent), chunk);
        if (w <= 0) {
            ESP_LOGW(TAG, "porta TX: write failed");
            return false;
        }
        sent += (size_t)w;
    }
    return true;
}

// Ring of recent events: the window a reader may fall behind by before it skips some (sk_ring_gaps).
// At 64, about 27 s on a quiet band and 13 s on a busy one with FT8 and FT4, so a stalled web server lost
// events in under a minute (2026-11-07). 128, at 180 bytes an event, adds 11.5 KB of internal
// RAM, which is all the S3FN8 has (no PSRAM); more waits for a heap reading (sk_heap_min below).
// docs/architecture/sidekick.md, Port A. A page that has been away reads /api/state (s_state below)
// instead of relying on this.
#define RING_LEN 128

static event_t s_ring[RING_LEN];
static uint32_t s_next_seq = 1;     // 0 is "before anything", so a new client gets all
static SemaphoreHandle_t s_lock;
// The station as it is now, built from the same events (event_state.h); s_lock covers it.
static event_state_t s_state;

// The ring's next seq as the main board was last seen to have restarted (event_state_boot()), 0 if it
// has not been: a reader whose cursor is before it holds the station of the start before, and is told so
// (event_ring_restarted()). s_lock covers it.
static uint32_t s_restart_floor;

// Ring-buffer gaps (get_events() below): the browser's `since` cursor landed
// behind the oldest event the ring still has, so at least one event -- worst
// case, a TX_HUD falling edge -- was silently skipped. Counted, not just
// logged, for the same reason: a number the operator can watch move is worth
// more than "check the serial log."
static volatile uint32_t s_ring_gap_events;

// The receive task writes and an httpd handler reads, on different tasks.
// s_lock covers the ring and the action-reply slot below. It is not recursive:
// ring_push and the reply helpers take it themselves, so neither may be called
// while it is already held. Critical sections stay a memcpy, or storing OK,
// the reason, then the verb.
static void lock_take(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
}

static void lock_give(void)
{
    xSemaphoreGive(s_lock);
}

static uint32_t now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

// The snapshot is noted in the same critical section as the ring, so a reader
// that sees the new head also sees the event in /api/state.
static void ring_push(event_t *e)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    e->seq = s_next_seq++;
    s_ring[e->seq % RING_LEN] = *e;
    event_state_note(&s_state, e, now_ms());
    xSemaphoreGive(s_lock);
}

void host_link_log(const char *text)
{
    event_t e;
    memset(&e, 0, sizeof(e));
    e.kind = PORTA_EVT_LOG;
    snprintf(e.u.log.text, sizeof(e.u.log.text), "%s", text);
    ESP_LOGW(TAG, "%s", e.u.log.text);
    ring_push(&e);
}

// JSON string escaping. Decoded FT8 text is normally plain ASCII, but it comes
// off a radio: a corrupt decode can contain anything, and one stray quote or
// backslash would turn the whole response into a parse error in the browser
// rather than one odd-looking row.
static void json_escape(const char *in, char *out, size_t out_cap)
{
    size_t w = 0;
    for (size_t i = 0; in[i] && w + 7 < out_cap; ++i) {
        const unsigned char c = (unsigned char)in[i];
        if (c == '"' || c == '\\') {
            out[w++] = '\\';
            out[w++] = (char)c;
        } else if (c < 0x20 || c == 0x7F) {
            w += (size_t)snprintf(&out[w], out_cap - w, "\\u%04x", c);
        } else {
            out[w++] = (char)c;
        }
    }
    out[w] = '\0';
}

// One /api/events row, comma-led after the first. Not under s_lock: `e` is the
// caller's copy.
// An events or state reply is written into one buffer and sent a few KB at a time. One chunk per row was
// six small socket writes an event (each chunk is its size, its data and a CRLF; the comma was a chunk too),
// so a full ring was hundreds of them, each held back by TCP until the last was acknowledged: one reply
// took 1 to 2.5 s and every other request waited behind it (2026-11-08). Events and state are served by the
// sender pool (http_worker.h), several at once, so each sender has a buffer of its own; one that runs on the
// server's task, only when the pool never started, has the first, which no sender then uses.
#define EVENTS_BATCH_BYTES 4096
typedef struct {
    char   buf[EVENTS_BATCH_BYTES];
    size_t len;
} batch_t;
static batch_t s_batches[HTTP_SENDERS];

static batch_t *batch_own(void)
{
    const int i = http_worker_sender_index();
    return &s_batches[i < 0 ? 0 : i];
}

static void batch_flush(httpd_req_t *req, batch_t *b)
{
    if (b->len > 0) {
        httpd_resp_send_chunk(req, b->buf, b->len);
        b->len = 0;
    }
}

static void batch_add(httpd_req_t *req, batch_t *b, const char *text)
{
    const size_t n = strlen(text);
    if (b->len + n > sizeof(b->buf)) {
        batch_flush(req, b);
    }
    if (n > sizeof(b->buf)) {
        httpd_resp_send_chunk(req, text, n);  // larger than the buffer: on its own
        return;
    }
    memcpy(b->buf + b->len, text, n);
    b->len += n;
}

static void batch_begin(httpd_req_t *req, batch_t *b)
{
    b->len = 0;
    batch_add(req, b, "{\"events\":[");
}

static void send_event_row(httpd_req_t *req, batch_t *b, const event_t *e, bool *first)
{
    // Worst case: text fully \u-escaped (6 bytes a char) plus a DECODE's
    // fixed fields, the largest (~165 bytes with v2's slot and dial), and the comma before it.
    char row[PORTA_EVENT_TEXT_MAX * 6 + 226];
    row[0] = ',';
    if (event_json(e, row + 1, sizeof(row) - 1) == 0) {
        return;
    }
    batch_add(req, b, *first ? row + 1 : row);
    *first = false;
}

// `lost` (/api/events only): events after the client's `since` are gone from the ring, so this
// reply does not carry everything since then; the page reads /api/state instead. `restarted`, with
// it: the main board restarted since the client's `since`, so what the page holds of the station,
// beyond what /api/state replaces, is the start before's.
static esp_err_t send_events_tail(httpd_req_t *req, batch_t *b, uint32_t head, bool lost, bool restarted)
{
    // `hold`: seconds the sidekick button has been held toward the AP reset (0
    // when not), `hold_of`: the seconds that complete it. It rides here because this is the one reply the page reads
    // every second.
    char tail[112];
    snprintf(tail, sizeof(tail), "],\"seq\":%" PRIu32 "%s%s,\"hold\":%d,\"hold_of\":%d}", head,
             lost ? ",\"lost\":1" : "", restarted ? ",\"restarted\":1" : "", wifi_prov_ap_reset_hold(),
             WIFI_PROV_AP_RESET_HOLD_SECS);
    batch_add(req, b, tail);
    batch_flush(req, b);
    return httpd_resp_send_chunk(req, NULL, 0);
}

// GET /api/events?since=<seq>
//
// Polling rather than server-sent events: ESP-IDF's httpd dispatches handlers
// on a single task, so a long-lived streaming response would block every other
// request, the status page included. A poll cannot wedge the server, costs a
// second of latency on a 15-second cadence, and matches the polled PORTA design
// so the whole chain works the same way.
static esp_err_t get_events(httpd_req_t *req)
{
    uint32_t since = 0;
    char query[64];
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK) {
        char val[24];
        if (httpd_query_key_value(query, "since", val, sizeof(val)) == ESP_OK) {
            since = (uint32_t)strtoul(val, NULL, 10);
        }
    }

    httpd_resp_set_type(req, "application/json");
    batch_t *b = batch_own();
    batch_begin(req, b);

    bool first = true;
    uint32_t head;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    head = s_next_seq;
    // A client whose cursor has left the ring (a busy slot and a backgrounded phone tab do it in
    // well under a minute) is told so, and reads /api/state rather than resuming partway.
    uint32_t from;
    bool lost = event_ring_from(since, head, RING_LEN, &from);
    if (lost) {
        s_ring_gap_events++;
    }
    // The main board restarted since this client last read: it is told, and sent no rows, since it
    // reads /api/state next. Not counted as a gap: nothing was skipped.
    const bool restarted = event_ring_restarted(since, s_restart_floor);
    if (restarted) {
        lost = true;
        from = head;
    }
    for (uint32_t s = from; s < head; ++s) {
        event_t e = s_ring[s % RING_LEN];
        if (e.seq != s) {
            lost = true;   // overwritten while we walked: skipped, and said so
            continue;
        }
        xSemaphoreGive(s_lock);
        send_event_row(req, b, &e, &first);
        xSemaphoreTake(s_lock, portMAX_DELAY);
    }
    xSemaphoreGive(s_lock);

    return send_events_tail(req, b, head, lost, restarted);
}

// GET /api/state?slots=<n>
//
// What a page that has just loaded needs to draw the station as it is now
// (event_state.h): the newest `n` decode slots (the page's own count, at most
// EVENT_STATE_SLOTS_CAP), every live queue entry, and the last slot state, TX
// HUD, USB status and radio state, in the order they happened. Same shape as
// /api/events, so the page applies it the same way and then polls
// /api/events?since= from its `seq`: anything newer than the snapshot is past
// that cursor, including a queue entry that changed while this was written.
static esp_err_t get_state(httpd_req_t *req)
{
    unsigned slots = 0;
    char query[64];
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK) {
        char val[24];
        if (httpd_query_key_value(query, "slots", val, sizeof(val)) == ESP_OK) {
            slots = (unsigned)strtoul(val, NULL, 10);
        }
    }

    httpd_resp_set_type(req, "application/json");
    batch_t *b = batch_own();
    batch_begin(req, b);

    bool first = true;
    event_t e;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const uint32_t head = s_next_seq;
    uint32_t after = 0;
    while (event_state_next(&s_state, after, head, slots, now_ms(), &e)) {
        xSemaphoreGive(s_lock);
        after = e.seq;
        send_event_row(req, b, &e, &first);
        xSemaphoreTake(s_lock, portMAX_DELAY);
    }
    xSemaphoreGive(s_lock);

    return send_events_tail(req, b, head, false, false);
}

// Last reply the host sent to an action, so the browser learns whether its
// clock actually landed. One outstanding action at a time is all the polled
// design allows, so a single slot is enough and a verb is enough to match it.
// CONFIG_GET/SET reuse the same slot with verb = PORTA_MSG_CONFIG_*.
// porta_rx publishes; httpd reads and resets. Every access takes s_lock.
// OK and the reason are stored before the verb (reply_publish_locked), so a
// handler that sees its verb is looking at this reply, not the previous one.
static uint8_t s_last_reply_verb;
static bool s_last_reply_ok;
static char s_last_reply_reason[PORTA_EVENT_TEXT_MAX + 1];

// The main board's HELLO: the protocol it speaks and its build, and when it last arrived (0: never).
// s_lock covers these.
static uint8_t  s_host_proto;
static char     s_host_version[PORTA_HELLO_VERSION_LEN + 1];
static uint32_t s_host_hello_ms;

// The main board's answer to the firmware message in flight (host_link_fw_*). The update task
// sends one message at a time and waits here; porta_rx fills the slot and gives the semaphore.
// s_lock covers the slot.
static SemaphoreHandle_t s_fw_reply_sem;
static uint8_t           s_fw_reply_type;  // 0: none waiting to be read
static porta_fw_reply_t  s_fw_reply;
static volatile bool     s_fw_active;      // a transfer is running: porta_rx reads without batching

// How many times wait_reply() has had to resend a CONFIG_GET because
// nothing answered halfway through the wait -- see that function. Relayed to
// the browser alongside the CRC/frame counters (sidekick_facts_json()) so a
// flaky link shows up as a number, not a vague slowness the operator can't
// attribute to anything.
static volatile uint32_t s_config_get_retries;

// Port A receive decoder. porta_rx_task() owns it; the HTTP side reads its
// counters for /api/config. Plain 32-bit reads of diagnostic counters, so no
// lock: a count one frame stale is still the right answer to "how healthy".
static porta_decoder_t s_rx_dec;

bool host_link_host_hello(uint8_t *proto_out, char *version_out, uint32_t *age_ms_out)
{
    lock_take();
    const bool seen = s_host_hello_ms != 0;
    if (proto_out) {
        *proto_out = s_host_proto;
    }
    if (version_out) {
        memcpy(version_out, s_host_version, sizeof(s_host_version));
    }
    if (age_ms_out) {
        *age_ms_out = seen ? now_ms() - s_host_hello_ms : 0;
    }
    lock_give();
    return seen;
}

bool host_link_linked(void)
{
    uint32_t age = 0;
    return host_link_host_hello(NULL, NULL, &age) && age < HOST_LINK_HELLO_FRESH_MS;
}

void host_link_health(char *out, size_t cap)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const uint32_t seq = s_next_seq;
    xSemaphoreGive(s_lock);
    snprintf(out, cap,
             "heap=%u min=%u big=%u dma=%u/%u seq=%" PRIu32 " gaps=%" PRIu32 " rx_ok=%" PRIu32 " crc=%" PRIu32,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_DMA),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DMA), seq, s_ring_gap_events,
             s_rx_dec.frames_ok, s_rx_dec.crc_errors);
}

// The key the CONFIG_GET under way asked for, "" for all of them, which wait_reply()'s retry resends.
// Only the main-board worker sends one, one at a time (http_worker.h).
static char s_config_get_key[PORTA_CONFIG_KEY_MAX + 1];

// CONFIG_GET all: VALUE frames arrive before the ACK; gather into JSON here.
#define CONFIG_JSON_MAX 3072
static char s_config_json[CONFIG_JSON_MAX];
static size_t s_config_json_len;
static bool s_config_json_first;
static bool s_config_gathering;

// Caller holds s_lock. The CONFIG_GET retry and the RX task both touch this
// buffer; the reset and an append must not interleave.
static void config_json_begin_locked(void)
{
    s_config_gathering = true;
    s_config_json_first = true;
    s_config_json[0] = '{';
    s_config_json[1] = '\0';
    s_config_json_len = 1;
}

static void config_json_begin(void)
{
    lock_take();
    config_json_begin_locked();
    lock_give();
}

static void config_json_add(const char *key, const char *value)
{
    if (!key || !value) {
        return;
    }
    // Static scratch: this runs on the porta_rx task (4 KB stack). Escaping
    // both key and value on the stack overflowed when the host replied.
    // Escaping stays outside the lock; the append is the shared part.
    static char esc_k[PORTA_CONFIG_KEY_MAX * 6 + 1];
    static char esc_v[PORTA_CONFIG_VALUE_MAX * 6 + 1];
    static char piece[sizeof(esc_k) + sizeof(esc_v) + 8];
    json_escape(key, esc_k, sizeof(esc_k));
    json_escape(value, esc_v, sizeof(esc_v));
    lock_take();
    if (!s_config_gathering) {
        lock_give();
        return;
    }
    const int n = snprintf(piece, sizeof(piece), "%s\"%s\":\"%s\"",
                           s_config_json_first ? "" : ",", esc_k, esc_v);
    if (n > 0 && s_config_json_len + (size_t)n + 2 < CONFIG_JSON_MAX) {
        memcpy(s_config_json + s_config_json_len, piece, (size_t)n + 1);
        s_config_json_len += (size_t)n;
        s_config_json_first = false;
    }
    lock_give();
}

// Ends gathering when the ACK arrives. Caller holds s_lock, and the verb is
// published before that hold ends, so a reader that sees the verb also sees
// a buffer nobody is still writing. The object is left open: the reply closes
// it after appending the sidekick's own facts (send_config_reply()).
static void config_json_stop_locked(void)
{
    s_config_gathering = false;
}

// The sidekick's facts about itself, as `"key":"value"` pairs with no braces.
// None depends on the main board, so every /api/config reply carries them,
// a failed one included: that is when "which firmware is this sidekick
// running" matters most. Built at reply time on the httpd task.
//   sk_crc_errors / sk_frames_ok  the main board -> sidekick direction, which
//                                 the main board cannot see; its own
//                                 counterparts are porta_crc_errors/frames_ok
//   sk_ring_gaps / sk_config_retries  the browser-facing side of this file
//   sk_heap_free / sk_heap_min / sk_heap_largest  internal heap now, its lowest since boot, and the
//                                 largest free block, in bytes: what the ring and the sockets can afford
//   sk_heap_dma_free / sk_heap_dma_largest  the part of it a DMA buffer can come from, and its largest
//                                 block: the internal heap includes 8 KB of RTC memory that is not
//   sk_alloc_fails / sk_alloc_fail_size / sk_alloc_fail_caps  allocations that failed since boot, and the
//                                 last one's bytes and MALLOC_CAP_* bits in hex (mem_watch.h)
//   sk_tcp_shed                   closed connections reset to get their memory back (net_health.h)
static size_t sidekick_facts_json(char *out, size_t cap)
{
    // The main board's build and protocol, from its HELLO: empty and 0 until one arrives (a main
    // board from before it sent one never does).
    char    host_version[PORTA_HELLO_VERSION_LEN + 1];
    char    host_proto[4], sk_proto[4];
    uint8_t proto = 0;
    uint32_t   hello_age = 0;
    const bool linked = host_link_host_hello(&proto, host_version, &hello_age) && hello_age < HOST_LINK_HELLO_FRESH_MS;
    snprintf(host_proto, sizeof(host_proto), "%u", (unsigned)proto);
    snprintf(sk_proto, sizeof(sk_proto), "%u", (unsigned)PORTA_PROTO_VERSION);
    char num[26][12];
    snprintf(num[0], sizeof(num[0]), "%" PRIu32, s_rx_dec.crc_errors);
    snprintf(num[1], sizeof(num[1]), "%" PRIu32, s_rx_dec.frames_ok);
    snprintf(num[2], sizeof(num[2]), "%" PRIu32, s_ring_gap_events);
    snprintf(num[3], sizeof(num[3]), "%" PRIu32, s_config_get_retries);
    snprintf(num[4], sizeof(num[4]), "%u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    snprintf(num[5], sizeof(num[5]), "%u", (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
    snprintf(num[6], sizeof(num[6]), "%u", (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    // The network's side of a stall (net_health.h, http_worker.h): a held peak at the slot count, or a
    // backlog peak at its limit, means new connections were dropped unanswered at some point since boot.
    const net_tcp_t tcp = net_health_last();
    snprintf(num[7], sizeof(num[7]), "%" PRIu32, tcp.used);
    snprintf(num[8], sizeof(num[8]), "%" PRIu32, net_health_held_peak());
    snprintf(num[9], sizeof(num[9]), "%" PRIu32, net_health_backlog_peak());
    snprintf(num[10], sizeof(num[10]), "%" PRIu32, http_worker_queue_peak(HTTP_WORKER_MAIN_BOARD));
    snprintf(num[11], sizeof(num[11]), "%" PRIu32, tcp.held);
    snprintf(num[12], sizeof(num[12]), "%" PRIu32, http_worker_held_peak_ms());
    snprintf(num[13], sizeof(num[13]), "%" PRIu32, http_worker_queue_peak(HTTP_WORKER_SENDERS));
    snprintf(num[14], sizeof(num[14]), "%" PRIu32, http_worker_stack_free(HTTP_WORKER_SENDERS));
    snprintf(num[15], sizeof(num[15]), "%" PRIu32, http_worker_send_cuts());
    snprintf(num[16], sizeof(num[16]), "%" PRIu32, http_worker_queue_peak(HTTP_WORKER_FILES));
    snprintf(num[17], sizeof(num[17]), "%u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_DMA));
    snprintf(num[18], sizeof(num[18]), "%u", (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DMA));
    snprintf(num[19], sizeof(num[19]), "%" PRIu32, mem_watch_fails());
    snprintf(num[20], sizeof(num[20]), "%" PRIu32, mem_watch_fail_size());
    snprintf(num[21], sizeof(num[21]), "%" PRIx32, mem_watch_fail_caps());
    snprintf(num[22], sizeof(num[22]), "%" PRIu32, net_health_shed_total());
    snprintf(num[23], sizeof(num[23]), "%" PRId32, gw_probe_quiet_s());
    snprintf(num[24], sizeof(num[24]), "%" PRIu32, gw_probe_rejoins());
    snprintf(num[25], sizeof(num[25]), "%" PRIu32, gw_probe_restarts());
    wifi_prov_link_strs_t wifi;
    wifi_prov_link_strs(&wifi);
    const struct {
        const char *key;
        const char *value;
    } facts[] = {
        { "sk_crc_errors", num[0] },
        { "sk_frames_ok", num[1] },
        { "sk_ring_gaps", num[2] },
        { "sk_config_retries", num[3] },
        { "sk_heap_free", num[4] },
        { "sk_heap_min", num[5] },
        { "sk_heap_largest", num[6] },
        { "sk_heap_dma_free", num[17] },
        { "sk_heap_dma_largest", num[18] },
        { "sk_alloc_fails", num[19] },
        { "sk_alloc_fail_size", num[20] },
        { "sk_alloc_fail_caps", num[21] },
        { "sk_tcp_shed", num[22] },
        { "sk_tcp_used", num[7] },
        { "sk_tcp_held", num[11] },
        { "sk_tcp_held_peak", num[8] },
        { "sk_tcp_backlog_peak", num[9] },
        { "sk_worker_queue_peak", num[10] },
        { "sk_httpd_held_peak_ms", num[12] },
        { "sk_send_queue_peak", num[13] },
        { "sk_send_stack_free", num[14] },
        { "sk_send_cuts", num[15] },
        { "sk_files_wait_peak", num[16] },
        { "sk_gw_quiet_s", num[23] },
        { "sk_net_rejoins", num[24] },
        { "sk_net_restarts", num[25] },
        { "sk_wifi_mode", wifi_prov_ap_active() ? "ap" : "station" },
        { "sk_network_name", wifi_prov_network_name() },
        { "sk_ip", wifi_prov_ip_str() },
        // The station link: signal in dBm, channel, and which access point; each empty while not joined.
        { "sk_rssi", wifi.rssi },
        { "sk_channel", wifi.channel },
        { "sk_bssid", wifi.bssid },
        { "sk_uptime", wifi_prov_uptime_str() },
        { "sk_fw_version", wifi_prov_fw_version() },
        // The app this sidekick serves: its own version, the app being part of its image, or the
        // build id of one pushed from the bench. A page stamped otherwise is older than what a
        // reload would get, and says so (webapp.md, Settings › Software update).
        { "sk_app", app_serve_build() },
        { "sk_proto", sk_proto },
        { "host_fw_version", host_version },
        { "host_proto", host_proto },
        // Whether a main board is there at all, on every reply, one that it did not answer included:
        // the app says "Main board not connected" from this, not from a timeout (webapp.md, The radio bar).
        { "host_linked", linked ? "1" : "0" },
        { "sk_ap_ssid", wifi_prov_ap_ssid() },
        { "sk_ap_default", wifi_prov_ap_default_ssid() },
        { "sk_ap_secured", wifi_prov_ap_secured() ? "1" : "0" },
    };
    static char esc[PORTA_CONFIG_VALUE_MAX * 6 + 1];  // the main-board worker only (config replies)
    size_t w = 0;
    out[0] = '\0';
    for (size_t i = 0; i < sizeof(facts) / sizeof(facts[0]); ++i) {
        json_escape(facts[i].value, esc, sizeof(esc));
        const int n = snprintf(out + w, cap - w, "%s\"%s\":\"%s\"",
                               w ? "," : "", facts[i].key, esc);
        if (n < 0 || (size_t)n >= cap - w) {
            out[w] = '\0';  // drop the fact that did not fit, keep the rest valid
            break;
        }
        w += (size_t)n;
    }
    return w;
}

// Sends a /api/config reply with the sidekick's facts appended: the main
// board's config when it answered (why == NULL; s_config_json, left open by
// config_json_stop()), or {"ok":false,"why":...} when it did not.
static esp_err_t send_config_reply(httpd_req_t *req, const char *why)
{
    // Static: config replies are served by the main-board worker (http_worker.h),
    // one at a time, and its stack is better spent elsewhere.
    static char facts[1280];
    static char esc[PORTA_EVENT_TEXT_MAX * 6 + 1];
    static char head[sizeof(esc) + 32];
    static char body[CONFIG_JSON_MAX];
    size_t body_len = 0;
    if (!why) {
        lock_take();
        body_len = s_config_json_len;
        if (body_len >= sizeof(body)) {
            body_len = sizeof(body) - 1;
        }
        memcpy(body, s_config_json, body_len);
        body[body_len] = '\0';
        lock_give();
    }
    const size_t facts_len = sidekick_facts_json(facts, sizeof(facts));
    httpd_resp_set_type(req, "application/json");
    if (why) {
        json_escape(why, esc, sizeof(esc));
        snprintf(head, sizeof(head), "{\"ok\":false,\"why\":\"%s\"%s", esc, facts_len ? "," : "");
        httpd_resp_sendstr_chunk(req, head);
    } else {
        httpd_resp_send_chunk(req, body, body_len);
        if (body_len > 1 && facts_len) {
            httpd_resp_sendstr_chunk(req, ",");
        }
    }
    // A zero-length chunk would end the response, so only send a real one.
    if (facts_len) {
        httpd_resp_send_chunk(req, facts, facts_len);
    }
    httpd_resp_sendstr_chunk(req, "}");
    return httpd_resp_send_chunk(req, NULL, 0);
}

// LOG_PAGE (docs/architecture/logging.md, The store on the main board): the reply is a burst of FILE_DATA
// rows, a TOTAL and the ACK, the shape CONFIG_GET-all has -- gathered here into a complete JSON body, so
// wait_message_reply() can send it as it is once the ACK arrives. The buffer starts as its own complete
// `{"ok":true,...` wrapper, the trick config_json_begin() uses, so there is nothing to assemble later.
#define FILE_ENTRIES_JSON_MAX 4096
static char s_file_entries_json[FILE_ENTRIES_JSON_MAX];
static size_t s_file_entries_json_len;
static bool s_file_entries_json_first;
static bool s_file_entries_gathering;
// LOG_PAGE's SUMMARY, once it arrives; and whether a row was left out for want of room, so the browser
// knows to carry on from the last row it got rather than take the page as the end.
static porta_log_summary_t s_file_entries_summary;
static bool s_file_entries_have_summary;
static bool s_file_entries_cut;
// Room kept at the end of the body for `],"total":…,"summary":{…},"cut":true}`, its pairs at their longest.
#define FILE_ENTRIES_JSON_TAIL (160 + PORTA_LOG_SUMMARY_PAIRS * (PORTA_BAND_MAX + PORTA_MODE_MAX + 40))

static void file_entries_json_begin(void)
{
    lock_take();
    s_file_entries_gathering = true;
    s_file_entries_json_first = true;
    s_file_entries_have_summary = false;
    s_file_entries_cut = false;
    strcpy(s_file_entries_json, "{\"ok\":true,\"entries\":[");
    s_file_entries_json_len = strlen(s_file_entries_json);
    lock_give();
}

// rst_sent/rst_rcvd pass through -99 (no report) as-is -- the same sentinel
// the wire carries, decoded by the browser rather than reinterpreted here.
static void file_entries_json_add(const porta_qso_entry_row_t *e)
{
    if (!e) {
        return;
    }
    // Static scratch: this runs on the porta_rx task (4 KB stack), same as
    // config_json_add() above -- these buffers were stack-local (like that
    // function's were before its own fix) and, with mode/station_callsign
    // added on top of the original six fields, pushed this function's frame
    // to ~1.7 KB, enough on its own to overflow the task stack once the rest
    // of the call chain is counted. Field-found 2026-09-15: a live
    // GET /api/log/entries crashed porta_rx with a stack overflow.
    static char esc_band[PORTA_BAND_MAX * 6 + 1];
    static char esc_call[PORTA_CALLSIGN_MAX * 6 + 1];
    static char esc_grid[PORTA_GRID_MAX * 6 + 1];
    static char esc_freq[PORTA_FREQ_MAX * 6 + 1];
    static char esc_my_grid[PORTA_GRID_MAX * 6 + 1];
    static char esc_comment[PORTA_COMMENT_MAX * 6 + 1];
    static char esc_mode[PORTA_MODE_MAX * 6 + 1];
    static char esc_station_callsign[PORTA_CALLSIGN_MAX * 6 + 1];
    static char esc_my_pota_ref[PORTA_POTA_REF_MAX * 6 + 1];
    static char esc_my_sota_ref[PORTA_SOTA_REF_MAX * 6 + 1];
    json_escape(e->band, esc_band, sizeof(esc_band));
    json_escape(e->call, esc_call, sizeof(esc_call));
    json_escape(e->grid, esc_grid, sizeof(esc_grid));
    json_escape(e->freq, esc_freq, sizeof(esc_freq));
    json_escape(e->my_grid, esc_my_grid, sizeof(esc_my_grid));
    json_escape(e->comment, esc_comment, sizeof(esc_comment));
    json_escape(e->mode, esc_mode, sizeof(esc_mode));
    json_escape(e->station_callsign, esc_station_callsign, sizeof(esc_station_callsign));
    json_escape(e->my_pota_ref, esc_my_pota_ref, sizeof(esc_my_pota_ref));
    json_escape(e->my_sota_ref, esc_my_sota_ref, sizeof(esc_my_sota_ref));
    static char piece[sizeof(esc_band) + sizeof(esc_call) + sizeof(esc_grid) + sizeof(esc_freq) +
              sizeof(esc_my_grid) + sizeof(esc_comment) + sizeof(esc_mode) +
              sizeof(esc_station_callsign) + sizeof(esc_my_pota_ref) + sizeof(esc_my_sota_ref) + 200];
    lock_take();
    // Once a row was left out for want of room, so is every row after it: the page ends at its last row whole,
    // and the next is asked from it. A shorter row further on could still fit, and a page with a hole in it lost
    // the row in the hole for good (bench, 2026-11-28, decodes missing from the heard ring's pages).
    if (!s_file_entries_gathering || s_file_entries_cut) {
        lock_give();
        return;
    }
    char date[12] = "";
    if (e->date != 0) {
        snprintf(date, sizeof(date), "%08lu", (unsigned long)e->date);
    }
    const int n = snprintf(piece, sizeof(piece),
                           "%s{\"id\":%lu,\"date\":\"%s\",%s\"time\":\"%s\",\"band\":\"%s\",\"call\":\"%s\","
                           "\"rst_sent\":%d,\"rst_rcvd\":%d,\"grid\":\"%s\",\"freq\":\"%s\","
                           "\"my_grid\":\"%s\",\"comment\":\"%s\",\"mode\":\"%s\","
                           "\"station_callsign\":\"%s\",\"my_pota_ref\":\"%s\","
                           "\"my_sota_ref\":\"%s\"}",
                           s_file_entries_json_first ? "" : ",", (unsigned long)e->id, date,
                           (e->flags & PORTA_ROW_IMPORTED) ? "\"imported\":1," : "", e->time_on, esc_band,
                           esc_call, e->rst_sent, e->rst_rcvd, esc_grid, esc_freq,
                           esc_my_grid, esc_comment, esc_mode, esc_station_callsign,
                           esc_my_pota_ref, esc_my_sota_ref);
    if (n > 0 && s_file_entries_json_len + (size_t)n + FILE_ENTRIES_JSON_TAIL < FILE_ENTRIES_JSON_MAX) {
        memcpy(s_file_entries_json + s_file_entries_json_len, piece, (size_t)n + 1);
        s_file_entries_json_len += (size_t)n;
        s_file_entries_json_first = false;
    } else {
        s_file_entries_cut = true;
    }
    lock_give();
}

static void file_entries_json_summary(const porta_log_summary_t *sum)
{
    lock_take();
    if (s_file_entries_gathering) {
        s_file_entries_summary = *sum;
        s_file_entries_have_summary = true;
    }
    lock_give();
}

// Caller holds s_lock. The verb is published before that hold ends. Room for the tail is kept by
// file_entries_json_add(), so it always fits.
static void file_entries_json_end_locked(void)
{
    if (!s_file_entries_gathering) {
        return;
    }
    // Static: this runs on the porta_rx task's 4 KB stack (file_entries_json_add()'s note).
    static char tail[FILE_ENTRIES_JSON_TAIL];
    static char esc_band[PORTA_BAND_MAX * 6 + 1];
    static char esc_mode[PORTA_MODE_MAX * 6 + 1];
    int n = snprintf(tail, sizeof(tail), "]");
    if (s_file_entries_have_summary) {
        const porta_log_summary_t *m = &s_file_entries_summary;
        char first[12] = "", last[12] = "";
        if (m->first_date) snprintf(first, sizeof(first), "%08lu", (unsigned long)m->first_date);
        if (m->last_date) snprintf(last, sizeof(last), "%08lu", (unsigned long)m->last_date);
        n += snprintf(tail + n, sizeof(tail) - (size_t)n,
                      ",\"total\":%lu,\"summary\":{\"first\":\"%s\",\"last\":\"%s\",\"days\":%u,\"pairs_total\":%u,\"pairs\":[",
                      (unsigned long)m->total, first, last, (unsigned)m->days, (unsigned)m->pairs_total);
        for (size_t i = 0; i < m->pair_count && i < PORTA_LOG_SUMMARY_PAIRS; ++i) {
            json_escape(m->pairs[i].band, esc_band, sizeof(esc_band));
            json_escape(m->pairs[i].mode, esc_mode, sizeof(esc_mode));
            n += snprintf(tail + n, sizeof(tail) - (size_t)n, "%s{\"band\":\"%s\",\"mode\":\"%s\",\"n\":%u}",
                          i ? "," : "", esc_band, esc_mode, (unsigned)m->pairs[i].count);
        }
        n += snprintf(tail + n, sizeof(tail) - (size_t)n, "]}");
    }
    if (s_file_entries_cut) {
        n += snprintf(tail + n, sizeof(tail) - (size_t)n, ",\"cut\":true");
    }
    n += snprintf(tail + n, sizeof(tail) - (size_t)n, "}");
    if (s_file_entries_json_len + (size_t)n < FILE_ENTRIES_JSON_MAX) {
        memcpy(s_file_entries_json + s_file_entries_json_len, tail, (size_t)n + 1);
        s_file_entries_json_len += (size_t)n;
    }
    s_file_entries_gathering = false;
}

// One read of the reply slot. reason is only filled when ready, and it is a
// copy: the caller uses it after releasing s_lock.
struct reply_view {
    bool ready;
    bool ok;
    char reason[PORTA_EVENT_TEXT_MAX + 1];
};

// Caller holds s_lock.
static void reply_capture_locked(uint8_t verb, struct reply_view *out)
{
    out->ready = s_last_reply_verb == verb;
    if (!out->ready) {
        return;
    }
    out->ok = s_last_reply_ok;
    memcpy(out->reason, s_last_reply_reason, sizeof(out->reason));
}

static void reply_read(uint8_t verb, struct reply_view *out)
{
    lock_take();
    reply_capture_locked(verb, out);
    lock_give();
}

// Caller holds s_lock. OK and the reason are stored before the verb.
static void reply_publish_locked(uint8_t verb, bool ok, const char *reason)
{
    s_last_reply_ok = ok;
    if (reason && reason[0] != '\0') {
        strncpy(s_last_reply_reason, reason, sizeof(s_last_reply_reason) - 1);
        s_last_reply_reason[sizeof(s_last_reply_reason) - 1] = '\0';
    } else {
        s_last_reply_reason[0] = '\0';
    }
    s_last_reply_verb = verb;
}

static void reply_reset(void)
{
    lock_take();
    s_last_reply_verb = 0;
    lock_give();
}

// Drops every in-progress gather. One action is outstanding, so clearing both
// is the same as clearing the one this request started.
static void gather_abandon(void)
{
    lock_take();
    s_config_gathering = false;
    s_file_entries_gathering = false;
    lock_give();
}

// STATION_FILE (docs/architecture/main_board.md, The settings file): the file's text, joined row by row in the
// same buffer as LOG_PAGE's, which is free while this runs. The text is the reply's whole body: it is the
// main board's JSON, with nothing of the sidekick's around it. A file longer than the buffer is refused
// whole, since a cut one would not parse.
static void station_text_begin(void)
{
    lock_take();
    s_file_entries_gathering = true;
    s_file_entries_cut = false;
    s_file_entries_json_len = 0;
    lock_give();
}

static void station_text_add(const char *text, size_t len)
{
    lock_take();
    if (s_file_entries_gathering) {
        if (s_file_entries_json_len + len < FILE_ENTRIES_JSON_MAX) {
            memcpy(s_file_entries_json + s_file_entries_json_len, text, len);
            s_file_entries_json_len += len;
        } else {
            s_file_entries_cut = true;
        }
    }
    lock_give();
}

// HEARD_PAGE (docs/architecture/decode.md, The heard ring): its rows, groups and summary gathered into the same buffer as LOG_PAGE's, which is
// free while this runs since one main-board request runs at a time, as `{"ok":true,"decodes":[rows],
// "groups":[...],"total":…,…}`. A row past the room kept for the tail is left out and the body says
// `"cut":true`: ask again from its last row.
static porta_heard_group_t s_heard_groups[PORTA_HEARD_GROUPS_MAX];
static size_t s_heard_group_count;
static porta_heard_summary_t s_heard_summary;
static bool s_heard_have_summary;
// The tail's longest: every group at its longest and the summary's members.
#define HEARD_JSON_GROUP_MAX 200
#define HEARD_JSON_TAIL (200 + PORTA_HEARD_GROUPS_MAX * HEARD_JSON_GROUP_MAX)

static void heard_json_begin(void)
{
    lock_take();
    s_file_entries_gathering = true;
    s_file_entries_json_first = true;
    s_file_entries_cut = false;
    s_heard_group_count = 0;
    s_heard_have_summary = false;
    strcpy(s_file_entries_json, "{\"ok\":true,\"decodes\":[");
    s_file_entries_json_len = strlen(s_file_entries_json);
    lock_give();
}

// On the porta_rx task's 4 KB stack: the scratch is static (file_entries_json_add()'s note).
static void heard_json_add(const porta_heard_row_t *r)
{
    static char piece[PORTA_HEARD_TEXT_MAX * 6 + 200];
    lock_take();
    // Once a row was left out, every later one is too (file_entries_json_add()'s note).
    if (s_file_entries_gathering && !s_file_entries_cut) {
        size_t n = porta_event_json_heard_row(piece + 1, sizeof(piece) - 1, r);
        if (n > 0) {
            piece[0] = ',';
            const char *at = s_file_entries_json_first ? piece + 1 : piece;
            n += s_file_entries_json_first ? 0 : 1;
            if (s_file_entries_json_len + n + HEARD_JSON_TAIL < FILE_ENTRIES_JSON_MAX) {
                memcpy(s_file_entries_json + s_file_entries_json_len, at, n + 1);
                s_file_entries_json_len += n;
                s_file_entries_json_first = false;
            } else {
                s_file_entries_cut = true;
            }
        }
    }
    lock_give();
}

static void heard_json_group(const porta_heard_group_t *g)
{
    lock_take();
    if (s_file_entries_gathering && s_heard_group_count < PORTA_HEARD_GROUPS_MAX) {
        s_heard_groups[s_heard_group_count++] = *g;
    }
    lock_give();
}

static void heard_json_summary(const porta_heard_summary_t *sum)
{
    lock_take();
    if (s_file_entries_gathering) {
        s_heard_summary = *sum;
        s_heard_have_summary = true;
    }
    lock_give();
}

// Caller holds s_lock. Room for the tail is kept by heard_json_add(), so it always fits.
static void heard_json_end_locked(void)
{
    if (!s_file_entries_gathering) {
        return;
    }
    static char tail[HEARD_JSON_TAIL];
    size_t n = (size_t)snprintf(tail, sizeof(tail), "],\"groups\":[");
    for (size_t i = 0; i < s_heard_group_count; ++i) {
        if (i) tail[n++] = ',';
        n += porta_event_json_heard_group(tail + n, sizeof(tail) - n, &s_heard_groups[i]);
    }
    tail[n++] = ']';
    tail[n] = '\0';
    if (s_heard_have_summary) {
        tail[n++] = ',';
        n += porta_event_json_heard_summary(tail + n, sizeof(tail) - n, &s_heard_summary);
    }
    n += (size_t)snprintf(tail + n, sizeof(tail) - n, "%s}", s_file_entries_cut ? ",\"cut\":true" : "");
    if (s_file_entries_json_len + n < FILE_ENTRIES_JSON_MAX) {
        memcpy(s_file_entries_json + s_file_entries_json_len, tail, n + 1);
        s_file_entries_json_len += n;
    }
    s_file_entries_gathering = false;
}

// Wait briefly for the host's ACK/NAK. One frame at PORTA_BAUD, answered
// from the main loop, so this is milliseconds -- but the browser should be
// told what happened rather than assuming success.
//
// An ACK names what it answers by one byte, which is a message type for
// CONFIG_GET and LOG_PAGE and an action verb for everything else, and the two
// numberings share one byte's range. So `message` says which this is: only a message gets a gathered
// body or a longer wait. One request is outstanding at a time (every route that
// waits here runs on the main-board worker, http_worker.h), so the byte alone
// matches the reply to its request.
static esp_err_t wait_reply(httpd_req_t *req, uint8_t verb, bool message)
{
    // CONFIG_GET-all can enqueue many VALUE frames (one per tick on the host),
    // so allow longer than a single ACTION. CONNECT may wait on USB enum.
    // LOG_PAGE is a burst of rows too, so it gets the same budget.
    int tries = 40;
    if (message) {
        tries = 200;
    } else if (verb == PORTA_ACT_CONNECT) {
        tries = 120;
    }
    const bool config_get = message && verb == PORTA_MSG_CONFIG_GET;
    // A main board that has stopped saying HELLO (its cable out, switched off, restarting) will not answer:
    // say so at once rather than hold this worker, and every request queued behind it, for the whole wait.
    // On the bench (2026-12-12) each config read took 4 s for as long as the cable was out. One look still
    // takes a reply already here.
    if (!host_link_linked()) {
        tries = 1;
    }

    // CONFIG_GET is a pure read -- resending it duplicates nothing, unlike an
    // ACTION verb (TUNE, QUEUE_REPLY, ...) where a duplicate could double up
    // a real side effect on the radio, so only this verb gets an automatic
    // retry. LOG_PAGE is not retried: its caller asks again from the last row
    // it got. Halfway through the
    // wait, not at the end: a lost request or a lost ACK/VALUE frame (CRC
    // failure, or the main board's outbound queue dropping it under load -- exactly
    // what the link-health counters below exist to measure) then costs one
    // extra round-trip instead of the whole timeout.
    const int retry_at = tries > 1 ? tries / 2 : -1;
    const uint32_t wait_t0 = now_ms();
    struct reply_view got = {0};
    for (int i = 0; i < tries && !got.ready; ++i) {
        if (i == retry_at && config_get) {
            // Same hold as the ready check: an ACK that landed since the last
            // poll is kept, and the buffer reset cannot tear an append.
            bool resend = false;
            lock_take();
            reply_capture_locked(verb, &got);
            if (!got.ready) {
                s_config_get_retries++;
                config_json_begin_locked();
                resend = true;
            }
            lock_give();
            if (resend) {
                uint8_t frame[PORTA_PROTO_MAX_FRAME];
                // The key the request asked for: a retry of one key's read must not come back as
                // the all-keys read, which carries the QRZ key masked.
                const size_t n = porta_proto_encode_config_get(s_config_get_key, frame, sizeof(frame));
                porta_send(frame, n);
            }
        } else {
            reply_read(verb, &got);
        }
        if (!got.ready) {
            vTaskDelay(pdMS_TO_TICKS(25));
        }
    }
    if (!got.ready) {
        lock_take();
        reply_capture_locked(verb, &got);
        if (!got.ready) {
            s_config_gathering = false;
                    s_file_entries_gathering = false;
        }
        lock_give();
    }

    // A slow wait holds every other request to the main board (they run one at a time on its worker): say
    // which message, how long, and whether the main board ever answered.
    const uint32_t wait_ms = now_ms() - wait_t0;
    if (wait_ms > HOST_LINK_SLOW_MS) {
        char line[PORTA_EVENT_TEXT_MAX + 1];
        snprintf(line, sizeof(line), "SK wait 0x%02x %lu ms%s", verb, (unsigned long)wait_ms, got.ready ? "" : " no ACK");
        host_link_log(line);
    }

    httpd_resp_set_type(req, "application/json");
    if (!got.ready) {
        ESP_LOGW(TAG, "no ACK for verb 0x%02x", verb);
        if (config_get) {
            return send_config_reply(req, "no reply from host");
        }
        return httpd_resp_sendstr(req, "{\"ok\":false,\"why\":\"no reply from host\"}");
    }
    if (got.ok) {
        if (config_get) {
            return send_config_reply(req, NULL);
        }
        if (message && (verb == PORTA_MSG_LOG_PAGE || verb == PORTA_MSG_HEARD_PAGE || verb == PORTA_MSG_STATION_FILE)) {
            static char body[FILE_ENTRIES_JSON_MAX];
            lock_take();
            size_t n = s_file_entries_json_len;
            if (n >= FILE_ENTRIES_JSON_MAX) {
                n = FILE_ENTRIES_JSON_MAX - 1;
            }
            memcpy(body, s_file_entries_json, n);
            lock_give();
            return httpd_resp_send(req, body, n);
        }
        return httpd_resp_sendstr(req, "{\"ok\":true}");
    }
    if (config_get) {
        return send_config_reply(req, got.reason);
    }
    char out[PORTA_EVENT_TEXT_MAX + 32];
    snprintf(out, sizeof(out), "{\"ok\":false,\"why\":\"%s\"}", got.reason);
    return httpd_resp_sendstr(req, out);
}

// An ACTION's ACK or NAK: {"ok":true} or {"ok":false,"why":...}.
static esp_err_t wait_action_reply(httpd_req_t *req, uint8_t verb)
{
    return wait_reply(req, verb, false);
}

// CONFIG_GET or LOG_PAGE: the body gathered from the frames before the ACK.
static esp_err_t wait_message_reply(httpd_req_t *req, uint8_t type)
{
    return wait_reply(req, type, true);
}

// POST /api/time  body: epoch_ms
//
// The browser is the clock source in a headless build -- it is the only device
// present that knows the time without internet, which is the case that matters:
// a cold radio on a summit will not decode until UTC is right, and NTP is
// unavailable exactly there. The host decides whether to act; if it is already
// correct it says so and changes nothing.
static esp_err_t post_time(httpd_req_t *req)
{
    char body[48] = {0};
    int received = httpd_req_recv(req, body, sizeof(body) - 1);
    if (received <= 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "no body");
        return ESP_FAIL;
    }

    const long long epoch_ms = strtoll(body, NULL, 10);
    if (epoch_ms <= 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad time");
        return ESP_FAIL;
    }

    uint8_t frame[PORTA_PROTO_MAX_FRAME];
    const size_t n = porta_proto_encode_set_clock((uint32_t)(epoch_ms / 1000),
                                                  (uint16_t)(epoch_ms % 1000),
                                                  frame, sizeof(frame));
    reply_reset();
    if (!porta_send(frame, n)) {
        return httpd_resp_sendstr(req, "{\"ok\":false,\"why\":\"host link busy\"}");
    }
    return wait_action_reply(req, PORTA_ACT_SET_CLOCK);
}

// POST /api/tx/cancel — abort in-flight TX / clear an armed pending TX.
static esp_err_t post_tx_cancel(httpd_req_t *req)
{
    // Drain any body so a client that POSTs with one does not leave bytes on
    // the socket for the next request on this keep-alive connection.
    char discard[64];
    while (httpd_req_recv(req, discard, sizeof(discard)) > 0) {
    }

    uint8_t frame[PORTA_PROTO_MAX_FRAME];
    const size_t n = porta_proto_encode_tx_cancel(frame, sizeof(frame));
    reply_reset();
    if (!porta_send(frame, n)) {
        return httpd_resp_sendstr(req, "{\"ok\":false,\"why\":\"host link busy\"}");
    }
    return wait_action_reply(req, PORTA_ACT_TX_CANCEL);
}

// POST /api/radio/connect — STATUS → 2 (start UAC + CAT sync). Token required.
static esp_err_t post_radio_connect(httpd_req_t *req)
{
    char discard[64];
    while (httpd_req_recv(req, discard, sizeof(discard)) > 0) {
    }

    uint8_t frame[PORTA_PROTO_MAX_FRAME];
    const size_t n = porta_proto_encode_connect(frame, sizeof(frame));
    reply_reset();
    if (!porta_send(frame, n)) {
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"why\":\"host link busy\"}");
    }
    return wait_action_reply(req, PORTA_ACT_CONNECT);
}

// POST /api/radio/tune — body "0" (or "off"), "1" (or "on"), or "1 <dial_hz>": Tune on that channel's dial, one
// the station listens to; with none, its first channel. Token required (keys TX).
static esp_err_t post_radio_tune(httpd_req_t *req)
{
    char body[32] = {0};
    int received = httpd_req_recv(req, body, sizeof(body) - 1);
    if (received < 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "no body");
        return ESP_FAIL;
    }
    while (received > 0) {
        const char c = body[received - 1];
        if (c != '\n' && c != '\r' && c != ' ' && c != '\t') {
            break;
        }
        body[--received] = '\0';
    }
    // The dial after the word, if any: "1 28074000".
    uint32_t dial_hz = 0;
    char *space = strchr(body, ' ');
    if (space) {
        *space = '\0';
        char *end = NULL;
        const unsigned long v = strtoul(space + 1, &end, 10);
        if (end == space + 1 || *end != '\0' || v == 0 || v > 4000000000ul) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "want 0, 1, or 1 and a dial in Hz");
            return ESP_FAIL;
        }
        dial_hz = (uint32_t)v;
    }
    bool on = false;
    if (strcmp(body, "1") == 0 || strcmp(body, "on") == 0 || strcmp(body, "true") == 0) {
        on = true;
    } else if (!space && (strcmp(body, "0") == 0 || strcmp(body, "off") == 0 ||
                          strcmp(body, "false") == 0)) {
        on = false;
    } else {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "want 0, 1, or 1 and a dial in Hz");
        return ESP_FAIL;
    }

    uint8_t frame[PORTA_PROTO_MAX_FRAME];
    const size_t n = porta_proto_encode_tune(on, dial_hz, frame, sizeof(frame));
    reply_reset();
    if (!porta_send(frame, n)) {
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"why\":\"host link busy\"}");
    }
    return wait_action_reply(req, PORTA_ACT_TUNE);
}

// POST /api/swr/start  body: "lo-hi-step,lo-hi-step,..." in kHz, at most PORTA_SWEEP_MAX_RANGES
// (docs/architecture/radio.md, The SWR sweep). Token required: it keys the transmitter. Progress arrives as SWEEP events on
// /api/events; stopping is /api/tx/cancel. The host validates the ranges and its state, so a
// refusal comes back as {"ok":false,"why":...}.
static esp_err_t post_swr_start(httpd_req_t *req)
{
    char body[96] = {0};
    int received = httpd_req_recv(req, body, sizeof(body) - 1);
    if (received <= 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "no body");
        return ESP_FAIL;
    }
    porta_sweep_range_t ranges[PORTA_SWEEP_MAX_RANGES];
    size_t count = 0;
    const char *p = body;
    while (*p) {
        char *end = NULL;
        const unsigned long lo = strtoul(p, &end, 10);
        if (end == p || *end != '-') {
            break;
        }
        p = end + 1;
        const unsigned long hi = strtoul(p, &end, 10);
        if (end == p || *end != '-') {
            break;
        }
        p = end + 1;
        const unsigned long step = strtoul(p, &end, 10);
        if (end == p || count >= PORTA_SWEEP_MAX_RANGES || lo > 0xFFFF || hi > 0xFFFF || step > 0xFFFF) {
            break;
        }
        ranges[count].lo_khz = (uint16_t)lo;
        ranges[count].hi_khz = (uint16_t)hi;
        ranges[count].step_khz = (uint16_t)step;
        ++count;
        p = end;
        if (*p == ',') {
            ++p;
        } else if (*p != '\0' && *p != '\n' && *p != '\r') {
            count = 0;
            break;
        }
    }
    if (count == 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "want lo-hi-step[,lo-hi-step...] in kHz");
        return ESP_FAIL;
    }

    uint8_t frame[PORTA_PROTO_MAX_FRAME];
    const size_t n = porta_proto_encode_sweep_start(ranges, count, frame, sizeof(frame));
    reply_reset();
    if (n == 0 || !porta_send(frame, n)) {
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"why\":\"host link busy\"}");
    }
    return wait_action_reply(req, PORTA_ACT_SWEEP_START);
}

static bool query_uint(httpd_req_t *req, const char *key, unsigned long dflt, unsigned long *out);

// ---- Listen (docs/architecture/listen.md) ------------------------------------------------------------------------
//
// The main board's LISTEN messages (porta_proto.h), a hundred a second while a page listens, go into two rings of
// their own (listen_ring.h), the audio and status in one and the waterfall's rows in the other, and never into
// the event ring, which holds the station's last 128 events. The page reads them by position a few times a
// second, and over WiFi is now and then a second or two late: the audio's ring holds long enough that it then
// loses rows and not speech. The rings' memory is taken when the first message arrives and given back when none
// has for LISTEN_IDLE_MS: this board has no PSRAM, and nothing listens most of the time. s_listen_lock covers
// both; it is never held with s_lock.
#define LISTEN_RING_BYTES 16384u   // a power of two (listen_ring.h): 2.6 s of audio, at 6.1 KB a second
#define LISTEN_ROWS_BYTES 8192u
#define LISTEN_REPLY_DEADLINE_MS 2000u    // a power of two: seven rows, 1.4 s of waterfall
#define LISTEN_IDLE_MS 5000u
static SemaphoreHandle_t s_listen_lock;
static listen_ring_t s_listen_ring;      // audio and status
static listen_ring_t s_listen_rows;
static uint32_t s_listen_frame_ms;       // when the last message arrived
static volatile uint32_t s_listen_no_memory;

// porta_rx's task.
static void listen_note(const porta_frame_t *f)
{
    xSemaphoreTake(s_listen_lock, portMAX_DELAY);
    if (!s_listen_ring.buf) {
        // Both or neither: one block, the rows' ring after the sound's.
        uint8_t *buf = heap_caps_malloc(LISTEN_RING_BYTES + LISTEN_ROWS_BYTES, MALLOC_CAP_INTERNAL);
        if (buf) {
            listen_ring_init(&s_listen_ring, buf, LISTEN_RING_BYTES, s_listen_ring.head);
            listen_ring_init(&s_listen_rows, buf + LISTEN_RING_BYTES, LISTEN_ROWS_BYTES, s_listen_rows.head);
        } else {
            s_listen_no_memory++;
        }
    }
    listen_ring_push(f->len > 0 && f->payload[0] == PORTA_LISTEN_ROW ? &s_listen_rows : &s_listen_ring, f->payload,
                     f->len);
    s_listen_frame_ms = now_ms();
    xSemaphoreGive(s_listen_lock);
}

// porta_rx's task, each time round: the ring's memory goes back once the stream has stopped.
static void listen_idle_check(void)
{
    if (!s_listen_ring.buf || now_ms() - s_listen_frame_ms < LISTEN_IDLE_MS) {
        return;
    }
    xSemaphoreTake(s_listen_lock, portMAX_DELAY);
    uint8_t *buf = s_listen_ring.buf;
    listen_ring_init(&s_listen_ring, NULL, 0, s_listen_ring.head);
    listen_ring_init(&s_listen_rows, NULL, 0, s_listen_rows.head);
    xSemaphoreGive(s_listen_lock);
    heap_caps_free(buf);
}

// GET /api/listen/data?since=<position>&rows=<position>
//
// Listen's stream from a position in each ring on, as bytes (listen_reply(), listen_ring.h): the two positions
// to ask from next, a flags byte, then records, each a length byte and a LISTEN payload (porta_proto.h, the
// Listen section) as the main board sent it, the audio's before the rows'. One sender's buffer of them at most:
// a page that got a full reply asks again at once. Open, as the event feed is: it is what is on the air.
static esp_err_t get_listen_data(httpd_req_t *req)
{
    unsigned long since = 0, rows = 0;
    query_uint(req, "since", 0, &since);
    query_uint(req, "rows", 0, &rows);
    batch_t *b = batch_own();
    xSemaphoreTake(s_listen_lock, portMAX_DELAY);
    const size_t n = listen_reply(&s_listen_ring, &s_listen_rows, (uint32_t)since, (uint32_t)rows, (uint8_t *)b->buf,
                                  sizeof(b->buf));
    xSemaphoreGive(s_listen_lock);
    // A page gives a read up after 0.8 s, and a few seconds at most (listen_core.js, giveUpAfter()): a reply
    // that has not gone by then is wanted by nobody, and at the usual deadline each one held a sender and 6 KB
    // for 20 s, which is all three senders and the heap after a few seconds without WiFi (listen.md, Measured).
    http_worker_reply_within(httpd_req_to_sockfd(req), LISTEN_REPLY_DEADLINE_MS);
    httpd_resp_set_type(req, "application/octet-stream");
    return httpd_resp_send(req, b->buf, (ssize_t)n);
}

// POST /api/listen  body: "off", or "on <rate_hz> <center_hz> <view_lo_hz> <view_hi_hz> <carrier_hz> <usb|lsb|am>"
//
// What Listen is to hear, whole, each time: the page sends it again every few seconds, and the main board
// gives the radio back to FT8 when it stops (PORTA_LISTEN_HOLD_MS). carrier 0 is a waterfall and no audio.
// Token required: it takes the station off its channels.
static esp_err_t post_listen(httpd_req_t *req)
{
    char body[96] = {0};
    const int received = httpd_req_recv(req, body, sizeof(body) - 1);
    bool on = false, ok = false;
    porta_listen_t want = {0};
    if (received > 0 && strncmp(body, "off", 3) == 0) {
        ok = true;
    } else if (received > 0) {
        unsigned long rate = 0, center = 0, lo = 0, hi = 0, carrier = 0;
        char side[4] = {0};
        if (sscanf(body, "on %lu %lu %lu %lu %lu %3s", &rate, &center, &lo, &hi, &carrier, side) == 6 &&
            (strcmp(side, "usb") == 0 || strcmp(side, "lsb") == 0 || strcmp(side, "am") == 0)) {
            for (uint8_t r = PORTA_LISTEN_RATE_48K; r <= PORTA_LISTEN_RATE_384K; ++r) {
                if (porta_listen_rate_hz(r) == rate) {
                    want.rate = r;
                    ok = true;
                }
            }
            want.center_hz = (uint32_t)center;
            want.view_lo_hz = (uint32_t)lo;
            want.view_hi_hz = (uint32_t)hi;
            want.carrier_hz = (uint32_t)carrier;
            want.side = side[0] == 'l' ? PORTA_LISTEN_SIDE_LOWER : side[0] == 'a' ? PORTA_LISTEN_SIDE_AM : PORTA_LISTEN_SIDE_UPPER;
            on = true;
        }
    }
    uint8_t frame[PORTA_PROTO_MAX_FRAME];
    const size_t n = ok ? porta_proto_encode_listen(on, &want, frame, sizeof(frame)) : 0;
    if (n == 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                            "want off, or on <rate_hz> <center_hz> <view_lo_hz> <view_hi_hz> <carrier_hz> <usb|lsb|am>");
        return ESP_FAIL;
    }
    reply_reset();
    if (!porta_send(frame, n)) {
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"why\":\"host link busy\"}");
    }
    return wait_action_reply(req, PORTA_ACT_LISTEN);
}

// POST /api/cq  body: "<mode> <dial_hz>", the channel to call on (porta_proto_parse_cq_body(),
// porta_proto.h). The main board refuses a channel it does not listen to, and picks the parity and
// the tries (docs/architecture/autoseq.md, Tries). Token required: this keys the transmitter.
static esp_err_t post_cq(httpd_req_t *req)
{
    char body[24] = {0};
    const int received = httpd_req_recv(req, body, sizeof(body) - 1);
    if (received > 0) {
        body[received] = '\0';
    }
    uint8_t mode = 0;
    uint32_t dial_hz = 0;
    if (received <= 0 || !porta_proto_parse_cq_body(body, &mode, &dial_hz)) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "body is <FT8|FT4> <dial_hz>");
        return ESP_FAIL;
    }
    uint8_t frame[PORTA_PROTO_MAX_FRAME];
    const size_t n = porta_proto_encode_cq_call(mode, dial_hz, frame, sizeof(frame));
    reply_reset();
    if (!porta_send(frame, n)) {
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"why\":\"host link busy\"}");
    }
    return wait_action_reply(req, PORTA_ACT_CQ_CALL);
}

// POST /api/radio/read  no body: ask the radio for its state (IF;). The answer arrives in the next
// config poll as radio_hz, radio_tx, radio_mode and radio_split. Token required like every POST.
static esp_err_t post_radio_read(httpd_req_t *req)
{
    uint8_t frame[PORTA_PROTO_MAX_FRAME];
    const size_t n = porta_proto_encode_radio_read(frame, sizeof(frame));
    reply_reset();
    if (!porta_send(frame, n)) {
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"why\":\"host link busy\"}");
    }
    return wait_action_reply(req, PORTA_ACT_RADIO_READ);
}

// POST /api/radio/ptt  body: "1" (TX PTT grounded) or "2" (TX PTT +5V): set the radio's PTT outputs
// for an amplifier, written to its EEPROM (docs/architecture/radio.md, Setting the PTT outputs). The
// main board answers at once; the write's progress arrives in later config polls as radio_ptt_write.
// Token required like every POST.
static esp_err_t post_radio_ptt(httpd_req_t *req)
{
    char body[8] = {0};
    const int received = httpd_req_recv(req, body, sizeof(body) - 1);
    if (received <= 0 || (body[0] != '1' && body[0] != '2')) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "body: 1 or 2");
        return ESP_FAIL;
    }
    uint8_t frame[PORTA_PROTO_MAX_FRAME];
    const size_t n = porta_proto_encode_radio_set_ptt((uint8_t)(body[0] - '0'), frame, sizeof(frame));
    reply_reset();
    if (!porta_send(frame, n)) {
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"why\":\"host link busy\"}");
    }
    return wait_action_reply(req, PORTA_ACT_RADIO_SET_PTT);
}

// POST /api/radio/setting  body: "<key>=<value>", such as radio_tune_pct=40: set one of the radio's own
// settings, written to its EEPROM and never stored by us (docs/architecture/radio.md, The radio's
// settings in Radio & bands). Which keys the main board takes is its own; this checks only the shape.
// The write's progress arrives in later config polls as radio_setting_write. Token required.
static esp_err_t post_radio_setting(httpd_req_t *req)
{
    char body[PORTA_RADIO_SETTING_MAX + 1] = {0};
    const int received = httpd_req_recv(req, body, sizeof(body) - 1);
    uint8_t frame[PORTA_PROTO_MAX_FRAME];
    const size_t n = received > 0 ? porta_proto_encode_radio_set_setting(body, frame, sizeof(frame)) : 0;
    if (n == 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "body: <key>=<value>");
        return ESP_FAIL;
    }
    reply_reset();
    if (!porta_send(frame, n)) {
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"why\":\"host link busy\"}");
    }
    return wait_action_reply(req, PORTA_ACT_RADIO_SET_SETTING);
}

// POST /api/queue/tries   body: "<entry_id> <tries>" (0 = the station default)
// POST /api/queue/parity  body: "<entry_id> <parity>" (0 even, 1 odd; the CQ only)
// Both address an entry by its id, as /api/queue/cancel does. Token required.
static esp_err_t post_queue_entry_u8(httpd_req_t *req, uint8_t verb)
{
    char body[24] = {0};
    const int received = httpd_req_recv(req, body, sizeof(body) - 1);
    if (received <= 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "no body");
        return ESP_FAIL;
    }
    body[received] = '\0';
    char *end = NULL;
    const unsigned long id = strtoul(body, &end, 10);
    char *end2 = NULL;
    const unsigned long value = strtoul(end, &end2, 10);
    if (id == 0 || id > 0xFFFFu || end2 == end || value > 0xFFu) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "want <entry_id> <value>");
        return ESP_FAIL;
    }

    uint8_t frame[PORTA_PROTO_MAX_FRAME];
    const size_t n = (verb == PORTA_ACT_QUEUE_TRIES)
                         ? porta_proto_encode_queue_tries((uint16_t)id, (uint8_t)value, frame, sizeof(frame))
                         : porta_proto_encode_queue_parity((uint16_t)id, (uint8_t)value, frame, sizeof(frame));
    reply_reset();
    if (!porta_send(frame, n)) {
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"why\":\"host link busy\"}");
    }
    return wait_action_reply(req, verb);
}

static esp_err_t post_queue_tries(httpd_req_t *req)
{
    return post_queue_entry_u8(req, PORTA_ACT_QUEUE_TRIES);
}

static esp_err_t post_queue_parity(httpd_req_t *req)
{
    return post_queue_entry_u8(req, PORTA_ACT_QUEUE_PARITY);
}

// POST /api/queue/cancel  body: entry_id (decimal). Not a queue position --
// see porta_queue_entry_event_t in porta_proto.h for why. Token required.
static esp_err_t post_queue_cancel(httpd_req_t *req)
{
    char body[16] = {0};
    int received = httpd_req_recv(req, body, sizeof(body) - 1);
    if (received <= 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "no body");
        return ESP_FAIL;
    }
    body[received] = '\0';
    const unsigned long id = strtoul(body, NULL, 10);
    if (id == 0 || id > 0xFFFFu) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad entry_id");
        return ESP_FAIL;
    }

    uint8_t frame[PORTA_PROTO_MAX_FRAME];
    const size_t n = porta_proto_encode_queue_cancel((uint16_t)id, frame, sizeof(frame));
    reply_reset();
    if (!porta_send(frame, n)) {
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"why\":\"host link busy\"}");
    }
    return wait_action_reply(req, PORTA_ACT_QUEUE_CANCEL);
}

// POST /api/queue/reply  body: decode_id (decimal), naming a decode the
// browser was shown rather than re-sending its text. Token required: this
// can key the transmitter.
static esp_err_t post_queue_reply(httpd_req_t *req)
{
    char body[16] = {0};
    int received = httpd_req_recv(req, body, sizeof(body) - 1);
    if (received <= 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "no body");
        return ESP_FAIL;
    }
    body[received] = '\0';
    const unsigned long id = strtoul(body, NULL, 10);
    if (id == 0 || id > 0xFFFFFFFFu) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad decode_id");
        return ESP_FAIL;
    }

    uint8_t frame[PORTA_PROTO_MAX_FRAME];
    const size_t n = porta_proto_encode_queue_reply((uint32_t)id, frame, sizeof(frame));
    reply_reset();
    if (!porta_send(frame, n)) {
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"why\":\"host link busy\"}");
    }
    return wait_action_reply(req, PORTA_ACT_QUEUE_REPLY);
}

static bool query_uint(httpd_req_t *req, const char *key, unsigned long dflt, unsigned long *out)
{
    *out = dflt;
    char query[96];
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK) {
        return false;
    }
    char val[16];
    if (httpd_query_key_value(query, key, val, sizeof(val)) != ESP_OK) {
        return false;
    }
    *out = strtoul(val, NULL, 10);
    return true;
}

// GET /api/log/entries?unsent=1&date=YYYYMMDD&call=K1ABC&before=<date>.<HHMM>.<id>&take=  -- parsed QSO rows:
// our own records newest first by date, time and ID, older than `before` (none: the newest), only those QRZ
// lacks with `unsent`, only `date`'s with `date`, only `call`'s with `call`, only this station's own with
// `own=1` (imported records otherwise too, each row of one carrying "imported":1); the reply carries `total`,
// how many match in all, and `summary`, what they add up to (first and last date, days, each band and mode). Open read:
// QSO log browsing is the category docs/architecture/system.md (Who may key the transmitter) opened up for
// the viewer and the event feed.
// Each row carries its record's `id` and `date`. A reply that ran out of room says `"cut":true`: ask again
// from its last row.
static esp_err_t get_log_entries(httpd_req_t *req)
{
    char query[160];
    char before[40] = {0};
    char val[16];
    porta_log_page_req_t page = {0};
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK) {
        httpd_query_key_value(query, "before", before, sizeof(before));
        if (httpd_query_key_value(query, "unsent", val, sizeof(val)) == ESP_OK && strcmp(val, "1") == 0) {
            page.flags |= PORTA_LOG_PAGE_UNSENT;
        }
        if (httpd_query_key_value(query, "own", val, sizeof(val)) == ESP_OK && strcmp(val, "1") == 0) {
            page.flags |= PORTA_LOG_PAGE_OWN;
        }
        // A callsign: letters, digits and '/', as the store keeps one, decoded (the page sends `/` as `%2F`).
        // Read whole however it was encoded: a value cut short to fit would read as no call at all.
        char raw[3 * PORTA_CALLSIGN_MAX + 2];
        const esp_err_t got = httpd_query_key_value(query, "call", raw, sizeof(raw));
        if (got != ESP_ERR_NOT_FOUND) {
            if (got != ESP_OK || !url_query_callsign(raw, page.call, sizeof(page.call), PORTA_CALLSIGN_MAX)) {
                httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad call");
                return ESP_FAIL;
            }
            page.flags |= PORTA_LOG_PAGE_CALL;
        }
        if (httpd_query_key_value(query, "date", val, sizeof(val)) == ESP_OK) {
            page.flags |= PORTA_LOG_PAGE_DATE;
            page.date = (uint32_t)strtoul(val, NULL, 10);
        }
    }
    unsigned long take = 10;
    query_uint(req, "take", take, &take);
    if (take == 0 || take > 255) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad take");
        return ESP_FAIL;
    }
    if (before[0] != '\0') {
        unsigned long d = 0, t = 0, id = 0;
        char tail = 0;
        if (sscanf(before, "%lu.%lu.%lu%c", &d, &t, &id, &tail) != 3 || t > 2359 || id > 0xFFFFFFFFul ||
            d > 99991231ul) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad before");
            return ESP_FAIL;
        }
        page.before_date = (uint32_t)d;
        page.before_time = (uint16_t)t;
        page.before_id = (uint32_t)id;
    }
    if ((page.flags & PORTA_LOG_PAGE_DATE) && page.date == 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad date");
        return ESP_FAIL;
    }
    page.take = (uint8_t)take;

    file_entries_json_begin();
    reply_reset();
    uint8_t frame[PORTA_PROTO_MAX_FRAME];
    const size_t n = porta_proto_encode_log_page_req(&page, frame, sizeof(frame));
    if (!porta_send(frame, n)) {
        gather_abandon();
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"why\":\"host link busy\"}");
    }
    return wait_message_reply(req, PORTA_MSG_LOG_PAGE);
}

// GET /api/heard?call=K1ABC&before=<seq>&take=  -- the main board's heard ring (docs/architecture/decode.md,
// The heard ring): every decode since it started, newest first, `call`'s as sender alone with `call`, older than `before` (a row's `s`; none: the
// newest). `decodes` are rows in /api/events' decode shape, `s` the ring's seq; `groups` each band and mode
// of what the filter matches, with its count, times, SNR now, median and best and the hourly medians; and
// `total`, `since`, `hour_end`, `wrapped`, `more_groups`, `more` and `lost`. Open read: it is what was heard
// on the air, as /api/events is. A reply out of room says `"cut":true`: ask again from its last row.
static esp_err_t get_heard(httpd_req_t *req)
{
    char query[96];
    porta_heard_page_req_t page = {0};
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK) {
        // A callsign, as /api/log/entries takes one.
        char raw[3 * PORTA_CALLSIGN_MAX + 2];
        const esp_err_t got = httpd_query_key_value(query, "call", raw, sizeof(raw));
        if (got != ESP_ERR_NOT_FOUND) {
            if (got != ESP_OK || !url_query_callsign(raw, page.call, sizeof(page.call), PORTA_CALLSIGN_MAX)) {
                httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad call");
                return ESP_FAIL;
            }
            page.flags |= PORTA_HEARD_PAGE_CALL;
        }
    }
    unsigned long before = 0;
    unsigned long take = 10;
    query_uint(req, "before", before, &before);
    query_uint(req, "take", take, &take);
    if (take == 0 || take > 255 || before > 0xFFFFFFFFul) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad take or before");
        return ESP_FAIL;
    }
    page.before = (uint32_t)before;
    page.take = (uint8_t)take;

    heard_json_begin();
    reply_reset();
    uint8_t frame[PORTA_PROTO_MAX_FRAME];
    const size_t n = porta_proto_encode_heard_page_req(&page, frame, sizeof(frame));
    if (!porta_send(frame, n)) {
        gather_abandon();
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"why\":\"host link busy\"}");
    }
    return wait_message_reply(req, PORTA_MSG_HEARD_PAGE);
}

// GET /api/station.json -- the station's settings file as the main board holds it, every radio's section
// in it, for the app's download and the help email. Open, as /api/config is: the main board masks the
// secrets before the text leaves it (station_file_text_masked()).
static esp_err_t get_station_file(httpd_req_t *req)
{
    station_text_begin();
    reply_reset();
    uint8_t frame[PORTA_PROTO_MAX_FRAME];
    const size_t n = porta_proto_encode_station_file_req(frame, sizeof(frame));
    if (!porta_send(frame, n)) {
        gather_abandon();
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"why\":\"host link busy\"}");
    }
    return wait_message_reply(req, PORTA_MSG_STATION_FILE);
}

// PATCH /api/log/entries?id=N  body: ADIF fields (`<app_qrzlog_logid:10>1234567890...`) to set on record N;
// a field of no length removes it. Token required: it changes the log.
static esp_err_t patch_log_entry(httpd_req_t *req)
{
    unsigned long id = 0;
    if (!query_uint(req, "id", 0, &id) || id == 0 || id > 0xFFFFFFFFul) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad id");
        return ESP_FAIL;
    }
    static char body[PORTA_LOG_SET_FIELDS_MAX + 2];  // static: the main-board worker's stack is small
    const int received = httpd_req_recv(req, body, sizeof(body) - 1);
    if (received <= 0 || (size_t)received > PORTA_LOG_SET_FIELDS_MAX) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, received <= 0 ? "no body" : "too long");
        return ESP_FAIL;
    }
    uint8_t frame[PORTA_PROTO_MAX_FRAME];
    const size_t n = porta_proto_encode_log_set((uint32_t)id, body, (size_t)received, frame, sizeof(frame));
    reply_reset();
    if (!porta_send(frame, n)) {
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"why\":\"host link busy\"}");
    }
    return wait_action_reply(req, PORTA_ACT_LOG_SET);
}

// DELETE /api/log/files[?file=] — delete every QSO, or one day's (YYYYMMDD.adi).
// Token required: destructive, same category as TX/config writes. Empty
// query matches the phone "Clear all ADI files" button (host LOCK still
// protects today's QSOs during TX/decode).
static esp_err_t delete_log_files(httpd_req_t *req)
{
    char filename[PORTA_FILENAME_MAX + 1] = {0};
    char query[96];
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK) {
        httpd_query_key_value(query, "file", filename, sizeof(filename));
    }

    reply_reset();
    uint8_t frame[PORTA_PROTO_MAX_FRAME];
    const size_t n = porta_proto_encode_file_delete(filename, frame, sizeof(frame));
    if (n == 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad filename");
        return ESP_FAIL;
    }
    if (!porta_send(frame, n)) {
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"why\":\"host link busy\"}");
    }
    return wait_action_reply(req, PORTA_ACT_FILE_DELETE);
}

// POST /api/log/import  body: records from the operator's QRZ logbook, or slices of them, one a line, each
// ADIF fields naming its QRZ ID (docs/architecture/webapp.md, QRZ sync). Each line goes to the main board as a
// LOG_IMPORT, one after another, each waiting for its answer, so the browser pays one round trip a batch.
// Token required: it changes the log. Answers how many were taken, and why each refused one was, by line.
#define LOG_IMPORT_BODY_MAX 3072
#define LOG_IMPORT_POLL_TICKS pdMS_TO_TICKS(10)
#define LOG_IMPORT_WAIT_TICKS pdMS_TO_TICKS(2000)
_Static_assert(LOG_IMPORT_POLL_TICKS >= 1, "the import's wait for each answer is at least a tick");
static esp_err_t post_log_import(httpd_req_t *req)
{
    static char body[LOG_IMPORT_BODY_MAX + 1];  // static: the main-board worker's stack is small
    if (req->content_len == 0 || req->content_len > LOG_IMPORT_BODY_MAX) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, req->content_len ? "too long" : "no body");
        return ESP_FAIL;
    }
    size_t got_n = 0;
    while (got_n < req->content_len) {
        const int r = httpd_req_recv(req, body + got_n, req->content_len - got_n);
        if (r <= 0) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "body cut short");
            return ESP_FAIL;
        }
        got_n += (size_t)r;
    }
    body[got_n] = '\0';
    static char out[640];
    size_t o = (size_t)snprintf(out, sizeof(out), "{\"ok\":true,\"refused\":[");
    unsigned taken = 0, line = 0, refused = 0;
    char *at = body;
    while (*at) {
        char *nl = strchr(at, '\n');
        const size_t len = nl ? (size_t)(nl - at) : strlen(at);
        const char *why = NULL;
        if (len > 0) {
            uint8_t frame[PORTA_PROTO_MAX_FRAME];
            const size_t n = porta_proto_encode_log_import(at, len, frame, sizeof(frame));
            reply_reset();
            if (n == 0) {
                why = "too long";
            } else if (!porta_send(frame, n)) {
                why = "host link busy";
            } else {
                // A tick at a time (10 ms here, CONFIG_FREERTOS_HZ 100), up to 2 s: the main board's write of a
                // record is about 40 ms. A wait shorter than a tick rounds to none, and every line was then given
                // up at once while the main board was still writing (bench, 2026-11-27).
                struct reply_view got = {0};
                for (TickType_t waited = 0; waited < LOG_IMPORT_WAIT_TICKS && !got.ready; waited += LOG_IMPORT_POLL_TICKS) {
                    reply_read(PORTA_ACT_LOG_IMPORT, &got);
                    if (!got.ready) {
                        vTaskDelay(LOG_IMPORT_POLL_TICKS);
                    }
                }
                if (!got.ready) {
                    reply_read(PORTA_ACT_LOG_IMPORT, &got);
                }
                if (!got.ready) {
                    why = "no reply from host";
                } else if (!got.ok) {
                    static char reason[PORTA_EVENT_TEXT_MAX + 1];
                    snprintf(reason, sizeof(reason), "%s", got.reason[0] ? got.reason : "refused");
                    why = reason;
                } else {
                    ++taken;
                }
            }
            if (why && o + 48 < sizeof(out)) {
                o += (size_t)snprintf(out + o, sizeof(out) - o, "%s{\"line\":%u,\"why\":\"%s\"}", refused ? "," : "", line, why);
                ++refused;
            }
            ++line;
        }
        if (!nl) {
            break;
        }
        at = nl + 1;
    }
    snprintf(out + o, sizeof(out) - o, "],\"taken\":%u,\"lines\":%u}", taken, line);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, out);
}

// Asks the main board to reset its own settings (and, with `logs`, delete its QSO logs) as the
// first half of a sidekick factory reset (wifi_prov.c). Waits for the host's ACK/NAK itself
// rather than answering a request, because the caller wipes this device only if the host did.
// Longer than a plain action's wait: clearing the log rewrites its journal.
bool host_link_factory_reset(bool logs, char *why, size_t why_len)
{
    const char *fail = NULL;
    uint8_t frame[PORTA_PROTO_MAX_FRAME];
    const size_t n = porta_proto_encode_factory_reset(logs ? PORTA_FACTORY_RESET_LOGS : 0,
                                                      frame, sizeof(frame));
    reply_reset();
    if (n == 0 || !porta_send(frame, n)) {
        fail = "host link busy";
    } else {
        struct reply_view got = {0};
        for (int i = 0; i < 160 && !got.ready; ++i) {
            reply_read(PORTA_ACT_FACTORY_RESET, &got);
            if (!got.ready) {
                vTaskDelay(pdMS_TO_TICKS(25));
            }
        }
        if (!got.ready) {
            fail = "no reply from host";
        } else if (!got.ok) {
            snprintf(why, why_len, "%s", got.reason[0] ? got.reason : "host refused");
            return false;
        }
    }
    if (fail) {
        snprintf(why, why_len, "%s", fail);
        return false;
    }
    return true;
}

// Puts the main board's decoder back to hunting for sync (porta_proto.h, PORTA_PROTO_RESYNC_LEN).
void host_link_resync(void)
{
    static const uint8_t filler[PORTA_PROTO_RESYNC_LEN];  // zeros: PORTA_PROTO_RESYNC_BYTE
    _Static_assert(PORTA_PROTO_RESYNC_BYTE == 0, "the filler is zero-initialised");
    porta_send(filler, sizeof(filler));
}

void host_link_fw_active(bool active)
{
    s_fw_active = active;
}

// Sends one firmware message and waits for the main board's answer of the same type.
static bool fw_exchange(const uint8_t *frame, size_t n, uint8_t type, int timeout_ms, porta_fw_reply_t *out)
{
    if (n == 0 || !s_fw_reply_sem) {
        return false;
    }
    lock_take();
    s_fw_reply_type = 0;
    lock_give();
    xSemaphoreTake(s_fw_reply_sem, 0);  // a reply that came after its wait gave up
    if (!porta_send(frame, n)) {
        return false;
    }
    const TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(timeout_ms);
    for (;;) {
        const TickType_t now = xTaskGetTickCount();
        if ((int32_t)(deadline - now) <= 0 || xSemaphoreTake(s_fw_reply_sem, deadline - now) != pdTRUE) {
            return false;
        }
        bool mine = false;
        lock_take();
        if (s_fw_reply_type == type) {
            *out = s_fw_reply;
            s_fw_reply_type = 0;
            mine = true;
        }
        lock_give();
        if (mine) {
            return true;
        }
    }
}

void host_link_update_mode(bool on)
{
    uint8_t      frame[PORTA_PROTO_MAX_FRAME];
    const size_t n = porta_proto_encode_update_mode(on, frame, sizeof(frame));
    if (n == 0 || !porta_send(frame, n)) {
        ESP_LOGW(TAG, "update mode %s: not sent", on ? "on" : "off");
    }
}

bool host_link_fw_begin(const porta_fw_begin_t *begin, int timeout_ms, porta_fw_reply_t *out)
{
    uint8_t frame[PORTA_PROTO_MAX_FRAME];
    return fw_exchange(frame, porta_proto_encode_fw_begin(begin, frame, sizeof(frame)), PORTA_MSG_FW_BEGIN, timeout_ms, out);
}

bool host_link_fw_chunk(uint32_t offset, const uint8_t *data, size_t len, int timeout_ms, porta_fw_reply_t *out)
{
    uint8_t frame[PORTA_PROTO_MAX_FRAME];
    return fw_exchange(frame, porta_proto_encode_fw_chunk(offset, data, len, frame, sizeof(frame)), PORTA_MSG_FW_CHUNK,
                       timeout_ms, out);
}

bool host_link_fw_end(bool abort, int timeout_ms, porta_fw_reply_t *out)
{
    uint8_t frame[PORTA_PROTO_MAX_FRAME];
    return fw_exchange(frame, porta_proto_encode_fw_end(abort, frame, sizeof(frame)), PORTA_MSG_FW_END, timeout_ms, out);
}

// GET /api/config — the station's settings as JSON, plus the sidekick's own
// facts on every reply (send_config_reply()). Open read: call/grid are on
// the air; WiFi secrets are not in this object.
static esp_err_t config_get_reply(httpd_req_t *req, const char *key)
{
    snprintf(s_config_get_key, sizeof(s_config_get_key), "%s", key);
    config_json_begin();
    reply_reset();
    uint8_t frame[PORTA_PROTO_MAX_FRAME];
    const size_t n = porta_proto_encode_config_get(key, frame, sizeof(frame));
    if (!porta_send(frame, n)) {
        gather_abandon();
        return send_config_reply(req, "host link busy");
    }
    return wait_message_reply(req, PORTA_MSG_CONFIG_GET);
}

static esp_err_t get_config(httpd_req_t *req)
{
    return config_get_reply(req, "");
}

// GET /api/qrz_key — the QRZ logbook key whole, which GET /api/config carries masked (the main
// board masks it there: station_mask_secret()). Token required: the web app needs the key to reach
// QRZ, and nobody else on the network should have it. The reply is the config shape, one key and
// the sidekick's facts.
static esp_err_t get_qrz_key(httpd_req_t *req)
{
    return config_get_reply(req, "qrz_key");
}

// PUT /api/config  body: one or more settings lines (key=value\n).
// Token required: this changes the station.
//
// A key the host refuses does not stop the keys after it: the refusals are
// independent, and some mean "saved, but" (channels' "VFO not moved" while
// TX is active). Stopping there silently dropped every later key, so a save
// made mid-QSO never applied the retry setting. The first refusal is still
// reported. A link failure does stop, since later keys would fail the same way.
static esp_err_t put_config(httpd_req_t *req)
{
    char body[1024];
    int received = httpd_req_recv(req, body, sizeof(body) - 1);
    if (received <= 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "no body");
        return ESP_FAIL;
    }
    body[received] = '\0';

    int applied = 0;
    int refused = 0;
    char first_why[PORTA_EVENT_TEXT_MAX + 1] = "";
    char *line = body;
    while (line && *line) {
        char *nl = strchr(line, '\n');
        if (nl) {
            *nl = '\0';
        }
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == ' ')) {
            line[--len] = '\0';
        }
        if (len > 0) {
            char *eq = strchr(line, '=');
            if (!eq || eq == line) {
                httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad line");
                return ESP_FAIL;
            }
            *eq = '\0';
            const char *key = line;
            const char *value = eq + 1;
            uint8_t frame[PORTA_PROTO_MAX_FRAME];
            const size_t n = porta_proto_encode_config_set(key, value, frame, sizeof(frame));
            if (n == 0) {
                httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad key/value");
                return ESP_FAIL;
            }
            reply_reset();
            if (!porta_send(frame, n)) {
                httpd_resp_set_type(req, "application/json");
                return httpd_resp_sendstr(req, "{\"ok\":false,\"why\":\"host link busy\"}");
            }
            struct reply_view got = {0};
            for (int i = 0; i < 40 && !got.ready; ++i) {
                reply_read(PORTA_MSG_CONFIG_SET, &got);
                if (!got.ready) {
                    vTaskDelay(pdMS_TO_TICKS(25));
                }
            }
            if (!got.ready) {
                httpd_resp_set_type(req, "application/json");
                return httpd_resp_sendstr(req, "{\"ok\":false,\"why\":\"no reply from host\"}");
            }
            if (!got.ok) {
                if (refused++ == 0) {
                    memcpy(first_why, got.reason, sizeof(first_why));
                }
            } else {
                ++applied;
            }
        }
        line = nl ? nl + 1 : NULL;
    }
    if (refused > 0) {
        char out[PORTA_EVENT_TEXT_MAX + 64];
        snprintf(out, sizeof(out), "{\"ok\":false,\"why\":\"%s\"}", first_why);
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, out);
    }
    if (applied == 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "empty");
        return ESP_FAIL;
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

// Link stress test. The run struct is touched only by porta_rx_task. HTTP
// posts a command and reads the snapshot below.
static porta_link_run_t s_link;
static porta_link_status_t s_link_pub;
static porta_link_status_t s_link_peer;
static bool s_link_peer_valid;
static int s_link_cmd;  // 1 rx, 3 stop
static uint32_t s_link_pass;
static uint32_t s_link_last_baud;

static void link_publish(uint32_t crc_errors)
{
    if (!s_lock || xSemaphoreTake(s_lock, pdMS_TO_TICKS(20)) != pdTRUE) {
        return;
    }
    porta_link_run_status(&s_link, crc_errors, &s_link_pub);
    s_link_peer_valid = s_link.peer_valid;
    if (s_link.peer_valid) {
        s_link_peer = s_link.peer;
    }
    xSemaphoreGive(s_lock);
}

static uint32_t s_link_hw_baud = PORTA_BAUD;
static uint32_t s_link_pending_baud;

static void link_set_uart_baud(porta_decoder_t *dec, uint32_t baud)
{
    uart_set_baudrate(PORTA_UART, baud);
    uart_flush_input(PORTA_UART);
    porta_decoder_resync(dec);
    s_link_hw_baud = baud;
}

static void link_apply_baud(porta_decoder_t *dec, uint32_t baud)
{
    link_set_uart_baud(dec, baud);
    porta_link_run_applied(&s_link, now_ms());
}

// The TX ring holds 4096 bytes. A 50 ms wait returns while that ring, and the
// set-rate frame behind it, are still queued, and the baud change clocks the
// rest out at the new rate. Poll until the ring is empty, and keep reading
// between polls.
static void link_flush_pending_baud(porta_decoder_t *dec)
{
    if (s_link_pending_baud == 0) {
        return;
    }
    if (uart_wait_tx_done(PORTA_UART, pdMS_TO_TICKS(5)) != ESP_OK) {
        return;
    }
    const uint32_t baud = s_link_pending_baud;
    s_link_pending_baud = 0;
    link_apply_baud(dec, baud);
    ESP_LOGI(TAG, "link baud %" PRIu32, baud);
}

static void link_restore_resting(porta_decoder_t *dec)
{
    if (porta_link_run_active(&s_link) || s_link_pending_baud != 0 ||
        s_link_hw_baud == PORTA_BAUD) {
        return;
    }
    if (uart_wait_tx_done(PORTA_UART, pdMS_TO_TICKS(5)) != ESP_OK) {
        return;
    }
    link_set_uart_baud(dec, PORTA_BAUD);
    ESP_LOGI(TAG, "link baud %" PRIu32, (uint32_t)PORTA_BAUD);
}

static void link_take_cmd(porta_decoder_t *dec)
{
    int cmd = 0;
    uint32_t pass = 0;
    uint32_t baud = 0;
    if (s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(20)) == pdTRUE) {
        cmd = s_link_cmd;
        pass = s_link_pass;
        baud = s_link_last_baud;
        s_link_cmd = 0;
        xSemaphoreGive(s_lock);
    }
    if (cmd == 3) {
        porta_link_run_stop(&s_link);
    } else if (cmd == 1 && !porta_link_run_active(&s_link)) {
        unsigned last = 0;
        for (unsigned i = 0; i < porta_link_rate_count(); ++i) {
            if (porta_link_rate_at(i) == baud) {
                last = i;
            }
        }
        // The UART test does not key the radio (operator, 2026-10-01).
        porta_link_run_begin(&s_link, esp_random(), pass, true, false, last, now_ms());
        (void)dec;
    }
}

static void link_pump(porta_decoder_t *dec)
{
    link_take_cmd(dec);
    uint8_t frame[PORTA_PROTO_MAX_FRAME];
    for (int i = 0; i < 16; ++i) {
        size_t free_sz = 0;
        if (uart_get_tx_buffer_free_size(PORTA_UART, &free_sz) != ESP_OK ||
            free_sz < PORTA_PROTO_MAX_FRAME) {
            break;
        }
        uint32_t apply = 0;
        const size_t n = porta_link_run_next(&s_link, now_ms(), dec->crc_errors, frame,
                                             sizeof(frame), &apply);
        if (n == 0) {
            break;
        }
        uart_write_bytes(PORTA_UART, (const char *)frame, n);
        if (apply != 0) {
            s_link_pending_baud = apply;
            break;
        }
    }
    link_flush_pending_baud(dec);
    link_restore_resting(dec);
    char note[PORTA_EVENT_TEXT_MAX + 1];
    if (porta_link_run_take_note(&s_link, note, sizeof(note)) > 0) {
        ESP_LOGI(TAG, "%s", note);
    }
    link_publish(dec->crc_errors);
}

static void link_on_frame(porta_decoder_t *dec, const porta_frame_t *frame)
{
    uint32_t switch_baud = 0;
    porta_link_run_on_frame(&s_link, frame, now_ms(), dec->crc_errors, &switch_baud);
    if (switch_baud != 0) {
        s_link_pending_baud = switch_baud;
    }
}

// Its own task rather than a poll in the beacon loop: events arrive
// continuously, and a second of latency would make a live viewer useless quite
// apart from overrunning the RX buffer.
static void porta_rx_task(void *arg)
{
    (void)arg;
    porta_decoder_init(&s_rx_dec);

    uint8_t buf[256];
    porta_frame_t frame;
    porta_qso_entry_row_t qrow;
    static porta_log_summary_t file_summary;  // static: the porta_rx task's stack is small
    static porta_heard_row_t heard_row;
    static porta_heard_group_t heard_group;
    static porta_heard_summary_t heard_summary;
    const char *station_text = NULL;
    size_t station_text_len = 0;
    uint32_t reported_crc = 0;

    while (1) {
        const int wait_ms = porta_link_run_active(&s_link) ? 2 : 50;
        int n;
        if (s_fw_active) {
            // uart_read_bytes() waits out its timeout unless the whole buffer fills, which would add
            // 50 ms to every chunk's 9-byte reply. Wait for one byte, then take what came with it.
            n = uart_read_bytes(PORTA_UART, buf, 1, pdMS_TO_TICKS(50));
            size_t more = 0;
            if (n == 1 && uart_get_buffered_data_len(PORTA_UART, &more) == ESP_OK && more > 0) {
                if (more > sizeof(buf) - 1) {
                    more = sizeof(buf) - 1;
                }
                const int m = uart_read_bytes(PORTA_UART, buf + 1, more, 0);
                if (m > 0) {
                    n += m;
                }
            }
        } else {
            n = uart_read_bytes(PORTA_UART, buf, sizeof(buf), pdMS_TO_TICKS(wait_ms));
        }
        listen_idle_check();
        for (int i = 0; i < n; ++i) {
            if (!porta_decoder_push(&s_rx_dec, buf[i], &frame)) {
                continue;
            }
            if (frame.type == PORTA_MSG_LINK_TEST || frame.type == PORTA_MSG_LINK_DATA) {
                link_on_frame(&s_rx_dec, &frame);
                continue;
            }
            if (frame.type == PORTA_MSG_LISTEN) {
                listen_note(&frame);
                continue;
            }
            {
                uint8_t          hello_proto = 0;
                char             hello_version[PORTA_HELLO_VERSION_LEN + 1];
                uint8_t          fw_type = 0;
                porta_fw_reply_t fw_reply;
                if (porta_proto_parse_hello(&frame, &hello_proto, hello_version)) {
                    lock_take();
                    if (strcmp(hello_version, s_host_version) != 0 || hello_proto != s_host_proto) {
                        ESP_LOGI(TAG, "main board: version %s, protocol v%u", hello_version, (unsigned)hello_proto);
                    }
                    s_host_proto = hello_proto;
                    memcpy(s_host_version, hello_version, sizeof(s_host_version));
                    const bool first = s_host_hello_ms == 0;
                    s_host_hello_ms = now_ms() ? now_ms() : 1;
                    lock_give();
                    // This sidekick has just started, so no update is running: one it was carrying
                    // out when it restarted (its own, or one it lost power in) is over.
                    if (first) {
                        host_link_update_mode(false);
                    }
                    continue;
                }
                uint32_t boot_id = 0;
                if (porta_proto_parse_boot(&frame, &boot_id)) {
                    // A main board that restarted: what was kept of the one before is dropped, a line
                    // in the log says so, and every reader behind that line is sent to /api/state. All
                    // under one hold of the lock: a reader served between the line and the mark would
                    // be handed the line's seq, which is not behind the mark, and never be told.
                    event_t line;
                    memset(&line, 0, sizeof(line));
                    line.kind = PORTA_EVT_LOG;
                    snprintf(line.u.log.text, sizeof(line.u.log.text), "main board restarted");
                    lock_take();
                    const bool restarted = event_state_boot(&s_state, boot_id);
                    if (restarted) {
                        line.seq = s_next_seq++;
                        s_ring[line.seq % RING_LEN] = line;
                        s_restart_floor = s_next_seq;
                    }
                    lock_give();
                    if (restarted) {
                        ESP_LOGW(TAG, "%s", line.u.log.text);
                    }
                    continue;
                }
                if (porta_proto_parse_fw_reply(&frame, &fw_type, &fw_reply)) {
                    lock_take();
                    s_fw_reply_type = fw_type;
                    s_fw_reply = fw_reply;
                    lock_give();
                    xSemaphoreGive(s_fw_reply_sem);
                    continue;
                }
            }
            // Parsed straight into the event, so every field the frame carries
            // reaches the browser: a field-by-field copy here once dropped the TX
            // HUD's not_keyed.
            event_t e;
            memset(&e, 0, sizeof(e));
            if (porta_proto_parse_log(&frame, &e.u.log.epoch_secs, e.u.log.text)) {
                e.kind = PORTA_EVT_LOG;
                // Tag "adv" so USB-C logs are not mistaken for sidekick ESP_LOG.
                ESP_LOGI("adv", "%s", e.u.log.text);
                ring_push(&e);
            } else if (porta_proto_parse_decode(&frame, &e.u.decode)) {
                const porta_decode_event_t *d = &e.u.decode;
                e.kind = PORTA_EVT_DECODE;
                ESP_LOGI("adv", "decode %+d dB %4u Hz %+.2f s %s%s%s%s",
                         d->snr, d->offset_hz, d->dt_centis / 100.0,
                         d->is_to_me ? "[me] " : "", d->is_cq ? "[cq] " : "",
                         d->is_recent_qso ? "[qso] " : "", d->text);
                ring_push(&e);
            } else if (porta_proto_parse_queue_entry(&frame, &e.u.queue)) {
                e.kind = PORTA_EVT_QUEUE_ENTRY;
                ring_push(&e);
            } else if (porta_proto_parse_slot_state(&frame, &e.u.slot)) {
                e.kind = PORTA_EVT_SLOT_STATE;
                ring_push(&e);
            } else if (porta_proto_parse_tx_hud(&frame, &e.u.tx_hud)) {
                e.kind = PORTA_EVT_TX_HUD;
                ring_push(&e);
            } else if (porta_proto_parse_usb_status(&frame, &e.u.usb)) {
                const porta_usb_status_event_t *usb = &e.u.usb;
                e.kind = PORTA_EVT_USB_STATUS;
                ESP_LOGI("adv", "USB %s: kind=%u vid=%04x pid=%04x",
                         usb->present ? "attach" : "detach", usb->kind, usb->vid, usb->pid);
                ring_push(&e);
            } else if (porta_proto_parse_radio_state(&frame, &e.u.radio)) {
                e.kind = PORTA_EVT_RADIO_STATE;
                ring_push(&e);
            } else if (porta_proto_parse_activity(&frame, &e.u.activity)) {
                e.kind = PORTA_EVT_ACTIVITY;
                ring_push(&e);
            } else if (porta_proto_parse_undecoded(&frame, &e.u.undecoded)) {
                e.kind = PORTA_EVT_UNDECODED;
                ring_push(&e);
            } else if (porta_proto_parse_sweep_event(&frame, &e.u.sweep)) {
                e.kind = PORTA_EVT_SWEEP;
                ring_push(&e);
            } else if (porta_proto_parse_file_entry_row(&frame, &qrow)) {
                file_entries_json_add(&qrow);
            } else if (porta_proto_parse_file_summary_row(&frame, &file_summary)) {
                file_entries_json_summary(&file_summary);
            } else if (porta_proto_parse_station_text(&frame, &station_text, &station_text_len)) {
                station_text_add(station_text, station_text_len);
            } else if (porta_proto_parse_heard_row(&frame, &heard_row)) {
                heard_json_add(&heard_row);
            } else if (porta_proto_parse_heard_group(&frame, &heard_group)) {
                heard_json_group(&heard_group);
            } else if (porta_proto_parse_heard_summary(&frame, &heard_summary)) {
                heard_json_summary(&heard_summary);
            } else {
                char cfg_key[PORTA_CONFIG_KEY_MAX + 1];
                char cfg_val[PORTA_CONFIG_VALUE_MAX + 1];
                uint8_t reply_verb = 0;
                char reply_reason[PORTA_EVENT_TEXT_MAX + 1];
                reply_reason[0] = '\0';
                if (porta_proto_parse_config_value(&frame, cfg_key, cfg_val)) {
                    config_json_add(cfg_key, cfg_val);
                } else if (porta_proto_parse_ack(&frame, &reply_verb)) {
                    lock_take();
                    switch (reply_verb) {
                    case PORTA_MSG_CONFIG_GET:
                        // The sidekick's own facts are added by the HTTP side
                        // at reply time (send_config_reply()), not here.
                        config_json_stop_locked();
                        break;
                    case PORTA_MSG_LOG_PAGE:
                        file_entries_json_end_locked();
                        break;
                    case PORTA_MSG_HEARD_PAGE:
                        heard_json_end_locked();
                        break;
                    case PORTA_MSG_STATION_FILE:
                        s_file_entries_gathering = false;
                        break;
                    default:
                        break;
                    }
                    if (reply_verb == PORTA_MSG_STATION_FILE && s_file_entries_cut) {
                        reply_publish_locked(reply_verb, false, "the settings file is too long to send");
                    } else {
                        reply_publish_locked(reply_verb, true, NULL);
                    }
                    lock_give();
                } else if (porta_proto_parse_nak(&frame, &reply_verb, reply_reason)) {
                    lock_take();
                    s_config_gathering = false;
                                    s_file_entries_gathering = false;
                    reply_publish_locked(reply_verb, false, reply_reason);
                    lock_give();
                    ESP_LOGW("adv", "refused action 0x%02x: %s", reply_verb, reply_reason);
                } else {
                    ESP_LOGW(TAG, "frame type 0x%02x len %u (no handler yet)",
                             frame.type, frame.len);
                }
            }
        }
        if (s_rx_dec.crc_errors != reported_crc) {
            reported_crc = s_rx_dec.crc_errors;
            ESP_LOGW(TAG, "link: %" PRIu32 " CRC errors, %" PRIu32 " frames ok",
                     s_rx_dec.crc_errors, s_rx_dec.frames_ok);
        }
        link_pump(&s_rx_dec);
    }
}

static esp_err_t get_link_test(httpd_req_t *req)
{
    porta_link_status_t st;
    porta_link_status_t peer;
    bool peer_ok = false;
    memset(&st, 0, sizeof(st));
    memset(&peer, 0, sizeof(peer));
    if (s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
        st = s_link_pub;
        peer = s_link_peer;
        peer_ok = s_link_peer_valid;
        xSemaphoreGive(s_lock);
    }
    char body[400];
    snprintf(body, sizeof(body),
             "{\"running\":%s,\"tune\":%s,\"passed\":%s,\"failed\":%s,"
             "\"baud\":%lu,\"tx\":%lu,\"ok\":%lu,\"drop\":%lu,\"dup\":%lu,\"bad\":%lu,\"crc\":%lu,"
             "\"peer\":%s}",
             st.running ? "true" : "false", st.tune ? "true" : "false",
             st.passed ? "true" : "false", st.failed ? "true" : "false",
             (unsigned long)st.baud, (unsigned long)st.tx_bytes, (unsigned long)st.frames_ok,
             (unsigned long)st.drops, (unsigned long)st.duplicates, (unsigned long)st.mismatches,
             (unsigned long)st.crc_errors,
             peer_ok ? "{\"baud\":0}" : "null");
    if (peer_ok) {
        snprintf(body, sizeof(body),
                 "{\"running\":%s,\"tune\":%s,\"passed\":%s,\"failed\":%s,"
                 "\"baud\":%lu,\"tx\":%lu,\"ok\":%lu,\"drop\":%lu,\"dup\":%lu,\"bad\":%lu,\"crc\":%lu,"
                 "\"peer\":{\"baud\":%lu,\"tx\":%lu,\"ok\":%lu,\"drop\":%lu,\"dup\":%lu,\"bad\":%lu,\"crc\":%lu}}",
                 st.running ? "true" : "false", st.tune ? "true" : "false",
                 st.passed ? "true" : "false", st.failed ? "true" : "false",
                 (unsigned long)st.baud, (unsigned long)st.tx_bytes, (unsigned long)st.frames_ok,
                 (unsigned long)st.drops, (unsigned long)st.duplicates,
                 (unsigned long)st.mismatches, (unsigned long)st.crc_errors,
                 (unsigned long)peer.baud, (unsigned long)peer.tx_bytes, (unsigned long)peer.frames_ok,
                 (unsigned long)peer.drops, (unsigned long)peer.duplicates,
                 (unsigned long)peer.mismatches, (unsigned long)peer.crc_errors);
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, body);
}

// "rx" is the final pass: 14 MB at PORTA_BAUD. "rx <bytes> <baud>" runs that
// one rate. bytes must be a porta_link_pass_at() value, and baud one
// porta_link_rate_at() value. The quota is not repeated at the rates below it.
// A newer candidate at the end of the list does not move this pass.
static bool link_parse_u32(const char **pp, uint32_t *out)
{
    const char *p = *pp;
    if (*p < '0' || *p > '9') {
        return false;
    }
    uint32_t v = 0;
    while (*p >= '0' && *p <= '9') {
        const uint32_t digit = (uint32_t)(*p - '0');
        if (v > (UINT32_MAX - digit) / 10u) {
            return false;
        }
        v = v * 10u + digit;
        p++;
    }
    *out = v;
    *pp = p;
    return true;
}

static bool link_parse_rx(const char *body, uint32_t *bytes, uint32_t *baud)
{
    if (body[0] == '\0' || strcmp(body, "rx") == 0) {
        *bytes = PORTA_LINK_PASS_BYTES;
        *baud = PORTA_BAUD;
        return true;
    }
    if (strncmp(body, "rx ", 3) != 0) {
        return false;
    }
    const char *p = body + 3;
    uint32_t got_bytes = 0;
    uint32_t got_baud = 0;
    if (!link_parse_u32(&p, &got_bytes) || *p != ' ') {
        return false;
    }
    p++;
    if (!link_parse_u32(&p, &got_baud) || *p != '\0') {
        return false;
    }
    if (!porta_link_pass_allowed(got_bytes) || !porta_link_rate_allowed(got_baud)) {
        return false;
    }
    *bytes = got_bytes;
    *baud = got_baud;
    return true;
}

static esp_err_t post_link_test(httpd_req_t *req)
{
    char body[40] = {0};
    int received = httpd_req_recv(req, body, sizeof(body) - 1);
    if (received < 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "no body");
        return ESP_FAIL;
    }
    int cmd = 1;
    uint32_t pass = PORTA_LINK_PASS_BYTES;
    uint32_t baud = porta_link_rate_at(porta_link_rate_count() - 1u);
    if (strcmp(body, "stop") == 0) {
        cmd = 3;
    } else if (!link_parse_rx(body, &pass, &baud)) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "want rx or stop");
        return ESP_FAIL;
    }
    bool busy = false;
    if (s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
        busy = s_link_pub.running && cmd != 3;
        if (!busy) {
            s_link_cmd = cmd;
            s_link_pass = pass;
            s_link_last_baud = baud;
        }
        xSemaphoreGive(s_lock);
    }
    httpd_resp_set_type(req, "application/json");
    if (busy) {
        return httpd_resp_sendstr(req, "{\"ok\":false,\"why\":\"already running\"}");
    }
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

void host_link_start(void)
{
    if (!s_lock) {
        s_lock = xSemaphoreCreateMutex();
    }
    if (!s_tx_lock) {
        s_tx_lock = xSemaphoreCreateMutex();
        s_listen_lock = xSemaphoreCreateMutex();
    }
    if (!s_fw_reply_sem) {
        s_fw_reply_sem = xSemaphoreCreateBinary();
    }
    event_state_init(&s_state);
    porta_link_run_init(&s_link);
    xTaskCreate(porta_rx_task, "porta_rx", 6144, NULL, 5, NULL);
}

void host_link_register_uris(httpd_handle_t server)
{
    if (!server) {
        return;
    }
    static const httpd_uri_t events = {
        .uri = "/api/events", .method = HTTP_GET, .handler = get_events,
    };
    static const httpd_uri_t state = {
        .uri = "/api/state", .method = HTTP_GET, .handler = get_state,
    };
    static const httpd_uri_t settime = {
        .uri = "/api/time", .method = HTTP_POST, .handler = post_time,
    };
    static const httpd_uri_t tx_cancel = {
        .uri = "/api/tx/cancel", .method = HTTP_POST, .handler = post_tx_cancel,
    };
    static const httpd_uri_t config_get = {
        .uri = "/api/config", .method = HTTP_GET, .handler = get_config,
    };
    static const httpd_uri_t qrz_key_get = {
        .uri = "/api/qrz_key", .method = HTTP_GET, .handler = get_qrz_key,
    };
    static const httpd_uri_t config_put = {
        .uri = "/api/config", .method = HTTP_PUT, .handler = put_config,
    };
    static const httpd_uri_t radio_connect = {
        .uri = "/api/radio/connect", .method = HTTP_POST, .handler = post_radio_connect,
    };
    static const httpd_uri_t radio_tune = {
        .uri = "/api/radio/tune", .method = HTTP_POST, .handler = post_radio_tune,
    };
    static const httpd_uri_t radio_read = {
        .uri = "/api/radio/read", .method = HTTP_POST, .handler = post_radio_read,
    };
    static const httpd_uri_t radio_ptt = {
        .uri = "/api/radio/ptt", .method = HTTP_POST, .handler = post_radio_ptt,
    };
    static const httpd_uri_t radio_setting = {
        .uri = "/api/radio/setting", .method = HTTP_POST, .handler = post_radio_setting,
    };
    static const httpd_uri_t swr_start = {
        .uri = "/api/swr/start", .method = HTTP_POST, .handler = post_swr_start,
    };
    static const httpd_uri_t link_test_get = {
        .uri = "/api/link-test", .method = HTTP_GET, .handler = get_link_test,
    };
    static const httpd_uri_t link_test_post = {
        .uri = "/api/link-test", .method = HTTP_POST, .handler = post_link_test,
    };
    static const httpd_uri_t cq = {
        .uri = "/api/cq", .method = HTTP_POST, .handler = post_cq,
    };
    static const httpd_uri_t queue_tries = {
        .uri = "/api/queue/tries", .method = HTTP_POST, .handler = post_queue_tries,
    };
    static const httpd_uri_t queue_parity = {
        .uri = "/api/queue/parity", .method = HTTP_POST, .handler = post_queue_parity,
    };
    static const httpd_uri_t queue_cancel = {
        .uri = "/api/queue/cancel", .method = HTTP_POST, .handler = post_queue_cancel,
    };
    static const httpd_uri_t queue_reply = {
        .uri = "/api/queue/reply", .method = HTTP_POST, .handler = post_queue_reply,
    };
    static const httpd_uri_t log_files_delete = {
        .uri = "/api/log/files", .method = HTTP_DELETE, .handler = delete_log_files,
    };
    static const httpd_uri_t log_entries = {
        .uri = "/api/log/entries", .method = HTTP_GET, .handler = get_log_entries,
    };
    static const httpd_uri_t log_entry_patch = {
        .uri = "/api/log/entries", .method = HTTP_PATCH, .handler = patch_log_entry,
    };
    static const httpd_uri_t heard = {
        .uri = "/api/heard", .method = HTTP_GET, .handler = get_heard,
    };
    static const httpd_uri_t station_file = {
        .uri = "/api/station.json", .method = HTTP_GET, .handler = get_station_file,
    };
    static const httpd_uri_t log_import = {
        .uri = "/api/log/import", .method = HTTP_POST, .handler = post_log_import,
    };
    static const httpd_uri_t listen_data = {
        .uri = "/api/listen/data", .method = HTTP_GET, .handler = get_listen_data,
    };
    static const httpd_uri_t listen = {
        .uri = "/api/listen", .method = HTTP_POST, .handler = post_listen,
    };
    // The event feed (and /api/state, the same events) is a read of radio data: open on principle, since anyone
    // may listen to what is on the air. Setting the host clock or keying the
    // transmitter changes the device, so those need the token. Station config
    // read is open (call/grid are on the air); writes are guarded. Connect /
    // tune are writes (UAC + CAT / TX tone). Call CQ / queue cancel, reply,
    // tries and parity all change device state (docs/architecture/webapp.md (Screens)) -- guarded like
    // connect/tune. Log files/entries are QSO-log reads, the same category
    // docs/architecture/system.md (Who may key the transmitter) already opened up for the event feed. Log delete is destructive —
    // PAIRING_REQUIRED. (/log's own raw viewer.html is retired -- app.html's
    // Operate view is the same event feed, same design system.)
    // `worker`: the handler sends to the main board and waits for its answer, so it runs on the main-board
    // worker (pairing_http_register_on_worker()) and every main-board request stays one at a time, which
    // wait_reply() needs. Events and state only read what porta_rx already holds, but a reply can be the whole
    // ring, sent at the client's pace, so they go to the sender pool. The link test's counters stay on the
    // server's task: a few bytes, on a bench tool.
    const struct {
        const httpd_uri_t *uri;
        pairing_policy_t policy;
        http_worker_id_t worker;
    } routes[] = {
        { &events, PAIRING_OPEN, HTTP_WORKER_SENDERS },
        { &state, PAIRING_OPEN, HTTP_WORKER_SENDERS },
        { &settime, PAIRING_REQUIRED, HTTP_WORKER_MAIN_BOARD },
        { &tx_cancel, PAIRING_REQUIRED, HTTP_WORKER_MAIN_BOARD },
        { &config_get, PAIRING_OPEN, HTTP_WORKER_MAIN_BOARD },
        { &config_put, PAIRING_REQUIRED, HTTP_WORKER_MAIN_BOARD },
        { &qrz_key_get, PAIRING_REQUIRED, HTTP_WORKER_MAIN_BOARD },
        { &radio_connect, PAIRING_REQUIRED, HTTP_WORKER_MAIN_BOARD },
        { &radio_tune, PAIRING_REQUIRED, HTTP_WORKER_MAIN_BOARD },
        { &radio_read, PAIRING_REQUIRED, HTTP_WORKER_MAIN_BOARD },
        { &radio_ptt, PAIRING_REQUIRED, HTTP_WORKER_MAIN_BOARD },
        { &radio_setting, PAIRING_REQUIRED, HTTP_WORKER_MAIN_BOARD },
        { &cq, PAIRING_REQUIRED, HTTP_WORKER_MAIN_BOARD },
        { &swr_start, PAIRING_REQUIRED, HTTP_WORKER_MAIN_BOARD },
        { &link_test_get, PAIRING_OPEN, HTTP_WORKER_NONE },
        { &link_test_post, PAIRING_REQUIRED, HTTP_WORKER_MAIN_BOARD },
        { &queue_cancel, PAIRING_REQUIRED, HTTP_WORKER_MAIN_BOARD },
        { &queue_reply, PAIRING_REQUIRED, HTTP_WORKER_MAIN_BOARD },
        { &queue_tries, PAIRING_REQUIRED, HTTP_WORKER_MAIN_BOARD },
        { &queue_parity, PAIRING_REQUIRED, HTTP_WORKER_MAIN_BOARD },
        { &log_files_delete, PAIRING_REQUIRED, HTTP_WORKER_MAIN_BOARD },
        { &log_entries, PAIRING_OPEN, HTTP_WORKER_MAIN_BOARD },
        { &heard, PAIRING_OPEN, HTTP_WORKER_MAIN_BOARD },
        { &station_file, PAIRING_OPEN, HTTP_WORKER_MAIN_BOARD },
        { &log_entry_patch, PAIRING_REQUIRED, HTTP_WORKER_MAIN_BOARD },
        { &log_import, PAIRING_REQUIRED, HTTP_WORKER_MAIN_BOARD },
        // Listen's stream is read like the event feed, by the sender pool; what it hears is a write.
        { &listen_data, PAIRING_OPEN, HTTP_WORKER_SENDERS },
        { &listen, PAIRING_REQUIRED, HTTP_WORKER_MAIN_BOARD },
    };
    _Static_assert(sizeof(routes) / sizeof(routes[0]) == PAIRING_ROUTES_HOST_LINK,
                   "host_link route count");
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); ++i) {
        const esp_err_t err = pairing_http_register_on_worker(server, routes[i].uri, routes[i].policy,
                                                              routes[i].worker);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "register %s failed: %s", routes[i].uri->uri, esp_err_to_name(err));
        }
    }
}
