// gw_probe.c -- see gw_probe.h.
#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "lwip/icmp.h"
#include "lwip/inet_chksum.h"
#include "lwip/ip4.h"
#include "lwip/pbuf.h"
#include "lwip/priv/tcpip_priv.h"
#include "lwip/raw.h"
#include "lwip/tcpip.h"

#include "fw_update.h"
#include "gw_probe.h"
#include "host_link.h"
#include "net_watch.h"
#include "wifi_prov.h"

static const char *TAG = "gw";

#define PROBE_EVERY_S 5
#define PROBE_ID      0x4d46  // "MF"
#define PROBE_DATA    8

// Survives a restart, not a power cycle: how the next start knows this watch restarted it, and how often.
#define MARK_MAGIC 0x67774d46u
static RTC_NOINIT_ATTR uint32_t s_mark;
static RTC_NOINIT_ATTR uint32_t s_restarts;

static struct raw_pcb *s_pcb;       // lwIP's thread only
static ip4_addr_t      s_gw;        // lwIP's thread only: whom the last echo went to
static uint16_t        s_seq;       // lwIP's thread only
static volatile uint32_t s_replies; // written on lwIP's thread, read on the main loop
static uint32_t        s_replies_seen;
static int64_t         s_last_reply_us = -1;
static uint32_t        s_rejoins;
static uint32_t        s_ticks;
static net_watch_t     s_watch;

// Every ICMP packet for this host comes here first. Ours is an echo reply from the gateway with our id; the
// rest go on to lwIP untouched.
static u8_t on_icmp(void *arg, struct raw_pcb *pcb, struct pbuf *p, const ip_addr_t *addr)
{
    (void)arg;
    (void)pcb;
    if (!IP_IS_V4(addr) || !ip4_addr_cmp(ip_2_ip4(addr), &s_gw) || p->len < IP_HLEN) {
        return 0;
    }
    const struct ip_hdr *ip = (const struct ip_hdr *)p->payload;
    const u16_t          hl = IPH_HL_BYTES(ip);
    if (p->len < hl + sizeof(struct icmp_echo_hdr)) {
        return 0;
    }
    const struct icmp_echo_hdr *echo = (const struct icmp_echo_hdr *)((const u8_t *)p->payload + hl);
    if (ICMPH_TYPE(echo) != ICMP_ER || echo->id != lwip_htons(PROBE_ID)) {
        return 0;
    }
    s_replies++;
    pbuf_free(p);
    return 1;
}

static err_t send_on_lwip(struct tcpip_api_call_data *call)
{
    (void)call;
    ip4_addr_t gw;
    if (!wifi_prov_gateway(&gw.addr) || gw.addr == 0) {
        return ERR_OK;
    }
    if (!s_pcb) {
        s_pcb = raw_new(IP_PROTO_ICMP);
        if (!s_pcb) {
            return ERR_MEM;
        }
        raw_recv(s_pcb, on_icmp, NULL);
        raw_bind(s_pcb, IP_ADDR_ANY);
    }
    struct pbuf *p = pbuf_alloc(PBUF_IP, sizeof(struct icmp_echo_hdr) + PROBE_DATA, PBUF_RAM);
    if (!p) {
        return ERR_MEM;  // counts as no answer, which a full heap is
    }
    struct icmp_echo_hdr *echo = (struct icmp_echo_hdr *)p->payload;
    memset(echo, 0, p->len);
    ICMPH_TYPE_SET(echo, ICMP_ECHO);
    echo->id = lwip_htons(PROBE_ID);
    echo->seqno = lwip_htons(++s_seq);
    echo->chksum = inet_chksum(echo, p->len);
    s_gw = gw;
    ip_addr_t to;
    ip_addr_copy_from_ip4(to, gw);
    raw_sendto(s_pcb, p, &to);
    pbuf_free(p);
    return ERR_OK;
}

void gw_probe_init(void)
{
    const bool ours = esp_reset_reason() == ESP_RST_SW && s_mark == MARK_MAGIC;
    if (esp_reset_reason() == ESP_RST_POWERON || s_restarts > 100000) {
        s_restarts = 0;  // RTC memory is noise at power on
    }
    s_mark = 0;
    if (ours) {
        char line[64];
        snprintf(line, sizeof(line), "SK restarted itself: gateway quiet, %" PRIu32 " since power on", s_restarts);
        ESP_LOGW(TAG, "%s", line);
        host_link_log(line);
    }
}

void gw_probe_tick(void)
{
    const bool station = !wifi_prov_ap_active();
    const bool online = wifi_prov_is_online();
    const bool probed = station && online && s_ticks % PROBE_EVERY_S == 0;
    if (probed) {
        struct tcpip_api_call_data call;
        tcpip_api_call(send_on_lwip, &call);
    }
    s_ticks++;

    const uint32_t replies = s_replies;
    const bool     replied = replies != s_replies_seen;
    s_replies_seen = replies;
    if (replied) {
        s_last_reply_us = esp_timer_get_time();
    }
    const net_watch_in_t in = {
        .station = station,
        .online = online,
        .busy = fw_update_busy() || fw_update_on_trial(),
        .probed = probed,
        .replied = replied,
        .uptime_s = (uint32_t)(esp_timer_get_time() / 1000000),
    };
    char line[64];
    switch (net_watch_step(&s_watch, &in)) {
    case NET_WATCH_REJOIN:
        s_rejoins++;
        if (gw_probe_quiet_s() >= NET_WATCH_REJOIN_S) {
            snprintf(line, sizeof(line), "SK gateway quiet %d s: rejoining", NET_WATCH_REJOIN_S);
        } else {
            snprintf(line, sizeof(line), "SK gateway answers %d or fewer of %d: rejoining", NET_WATCH_FEW,
                     NET_WATCH_WINDOW);
        }
        ESP_LOGW(TAG, "%s", line);
        host_link_log(line);
        wifi_prov_rejoin();
        break;
    case NET_WATCH_RESTART:
        ESP_LOGE(TAG, "gateway still not answering after the rejoin: restarting");
        s_mark = MARK_MAGIC;
        s_restarts++;
        esp_restart();
        break;
    case NET_WATCH_NONE:
        break;
    }
}

int32_t gw_probe_quiet_s(void)
{
    return s_last_reply_us < 0 ? -1 : (int32_t)((esp_timer_get_time() - s_last_reply_us) / 1000000);
}
uint32_t gw_probe_rejoins(void) { return s_rejoins; }
uint32_t gw_probe_restarts(void) { return s_restarts; }

void gw_probe_str(char *out, size_t cap)
{
    const int32_t quiet = gw_probe_quiet_s();
    if (quiet < 0) {
        snprintf(out, cap, "gw=- rejoin=%" PRIu32 " selfrst=%" PRIu32, s_rejoins, s_restarts);
    } else {
        snprintf(out, cap, "gw=%" PRId32 " rejoin=%" PRIu32 " selfrst=%" PRIu32, quiet, s_rejoins, s_restarts);
    }
}
