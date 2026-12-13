#include "wifi_prov.h"
#include "url_query.h"

#include <stdio.h>
#include <string.h>

#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_app_desc.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "ap_name.h"
#include "host_link.h"
#include "http_worker.h"
#include "mdns.h"
#include "pairing_http.h"
#include "pairing_http_cap.h"
#include "app_name.h"
#include "porta_proto.h"
#include "fw_update.h"
#include "tx_stall.h"
#include "web_page.h"
#include "wifi_move.h"
#include "app_serve.h"

static const char *TAG = "wifi_prov";

#define NVS_NAMESPACE "sidekick"
#define NVS_KEY_SSID  "wifi_ssid"
#define NVS_KEY_PASS  "wifi_pass"
// B55: set by the station status page's "Enter AP mode" button (post_ap_mode,
// below), read and cleared once at the top of wifi_prov_start(). One-shot by
// construction -- consumed before anything else runs, so it can never leave
// the device stuck re-forcing AP mode after an operator has since rejoined a
// network through the portal's own WiFi form.
#define NVS_KEY_FORCE_AP "force_ap"
// The AP's own name and WPA2 password (row rgg2). Absent keys mean the defaults:
// the SSID `micro-ft8.local` and this unit's MAC suffix (ap_name.h), and an
// open network.
#define NVS_KEY_AP_SSID "ap_ssid"
#define NVS_KEY_AP_PASS "ap_pass"

// WPA2 maxima, plus a NUL. Sized from the spec rather than guessed: an SSID is
// up to 32 bytes and a PSK up to 63 characters.
#define SSID_MAX 32
#define PASS_MAX 64
// WPA2 passphrases are 8 to 63 characters; the driver refuses anything else.
#define AP_PASS_MIN 8
#define AP_PASS_MAX 63

// Join attempts before giving up and raising the AP. Each retry costs a couple
// of seconds; the point is to fall back promptly rather than leave an operator
// staring at a device that looks dead but is quietly retrying forever. This is
// the *initial* boot-time join only -- an operator is typically present for
// that one, so fast feedback matters more than patience. See
// RECONNECT_MAX_RETRY for the very different case of losing an
// already-established connection.
#define JOIN_MAX_RETRY 5

// Retries before falling back to the AP after losing a connection that was
// already up and running -- deliberately much more patient than
// JOIN_MAX_RETRY, since the operator is very unlikely to be standing there
// watching a mid-session router reboot (which can easily take a minute or two)
// the way they are for an initial join. Not measured against a real router
// reboot's timing -- a reasonable guess, not a tuned number.
#define RECONNECT_MAX_RETRY 20

// Upper bound on the whole join attempt, retries included. This is a backstop,
// not the normal exit: every ordinary outcome sets one of the event bits. It
// exists because the alternative -- waiting forever -- turns any lost or
// unhandled event into a device that sits there with no AP, no station, and
// no way back in. The finished product has no serial console to explain that.
#define JOIN_TIMEOUT_MS (60 * 1000)

static EventGroupHandle_t s_events;
#define BIT_GOT_IP   BIT0
#define BIT_JOIN_FAIL BIT1

static int  s_retries;
static bool s_online;
// Field-found 2026-09-21: once joined, a sustained loss of the network (router
// reboot, moved out of range) retried JOIN_MAX_RETRY times and then just
// stopped -- BIT_JOIN_FAIL was set, but nothing was still waiting on it (that
// wait belongs to try_join()'s one call at boot, long since returned), so the
// device went permanently offline with no AP fallback until a manual power
// cycle. s_was_online, once true, is never reset -- it distinguishes "still
// trying the initial join" (existing behavior: give up, let wifi_prov_start()
// fall back to the AP) from "was connected, lost it" (new: fall back to the
// AP directly, since nothing is still waiting on BIT_JOIN_FAIL for this case).
static bool s_was_online;
static bool s_ap_active;
static char s_ssid[SSID_MAX + 1];
// The AP's saved name and password, loaded once at boot and on save so the
// per-poll /api/config facts never touch NVS. The password stays here and in
// NVS: no route returns it (docs/architecture/system.md, Who may key the
// transmitter -- a credential is not radio data).
// Seconds the button has been held toward the AP reset, 0 when it is not (row
// rgg2). The main loop writes it, the events reply reads it for the page's
// "keep holding" card. One word, written by one task: no lock.
static volatile int s_ap_reset_hold;
static char s_ap_ssid[SSID_MAX + 1];
static char s_ap_pass[AP_PASS_MAX + 1];
static httpd_handle_t s_httpd;

// Created at most once each. esp_netif_create_default_wifi_*() asserts on a
// duplicate if_key rather than returning an error, so calling it twice is a
// panic, not a failure to handle. That is exactly what happened on the
// stored-credentials-failed path: try_join() created the STA netif, the join
// failed, and start_ap() created it again for APSTA scanning.
static esp_netif_t *s_netif_sta;
static esp_netif_t *s_netif_ap;
static volatile int s_ap_clients;

static void ensure_sta_netif(void)
{
    if (!s_netif_sta) {
        s_netif_sta = esp_netif_create_default_wifi_sta();
        // ESP-IDF's own LWIP default (CONFIG_LWIP_LOCAL_HOSTNAME) is the
        // literal string "espressif" -- that's what a router's client list
        // shows unless this is set explicitly. Reuses the same name mDNS
        // already answers to rather than inventing a second one.
        esp_netif_set_hostname(s_netif_sta, WIFI_PROV_MDNS_HOST);
    }
}

// The AP's lease carries an address and a subnet only: no router (option 3),
// no DNS server (option 6). The sidekick has no uplink, so a router it offered
// would be a default route to nowhere, and a phone would try the AP first for
// internet before falling back to cellular -- which, on 2026-10-09, it did only
// some of the time (docs/architecture/sidekick.md, The access point). With no
// route out, the AP is a local link and internet can only go over cellular.
// Field-checked 2026-10-10 (that doc). The flags persist in the DHCP server object,
// which lives as long as the netif, so setting them once here covers every
// start of the AP.
#if CONFIG_LWIP_DHCPS_ADD_DNS
// With this on, IDF's DHCP server offers its own address as DNS whatever the
// DNS flag below says.
#error "CONFIG_LWIP_DHCPS_ADD_DNS must be off (sidekick/sdkconfig.defaults); delete sidekick/sdkconfig to regenerate it"
#endif
static void ap_lease_local_only(void)
{
    uint8_t offer = 0;
    esp_err_t rerr = esp_netif_dhcps_option(s_netif_ap, ESP_NETIF_OP_SET,
                                            ESP_NETIF_ROUTER_SOLICITATION_ADDRESS,
                                            &offer, sizeof(offer));
    esp_err_t derr = esp_netif_dhcps_option(s_netif_ap, ESP_NETIF_OP_SET,
                                            ESP_NETIF_DOMAIN_NAME_SERVER,
                                            &offer, sizeof(offer));
    if (rerr != ESP_OK || derr != ESP_OK) {
        ESP_LOGW(TAG, "AP lease options not cleared: router %s, DNS %s",
                 esp_err_to_name(rerr), esp_err_to_name(derr));
    } else {
        ESP_LOGI(TAG, "AP lease: address and subnet only (no router, no DNS)");
    }
}

static void ensure_ap_netif(void)
{
    if (!s_netif_ap) {
        s_netif_ap = esp_netif_create_default_wifi_ap();
        ap_lease_local_only();
    }
}

// ---------------------------------------------------------------------------
// Stored credentials
// ---------------------------------------------------------------------------

static bool creds_load(char *ssid, size_t ssid_len, char *pass, size_t pass_len)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK) {
        return false;
    }
    size_t n = ssid_len;
    bool ok = (nvs_get_str(h, NVS_KEY_SSID, ssid, &n) == ESP_OK) && ssid[0] != '\0';
    if (ok) {
        n = pass_len;
        // A missing password is legitimate: open networks exist.
        if (nvs_get_str(h, NVS_KEY_PASS, pass, &n) != ESP_OK) {
            pass[0] = '\0';
        }
    }
    nvs_close(h);
    return ok;
}

static bool creds_save(const char *ssid, const char *pass)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) {
        return false;
    }
    bool ok = nvs_set_str(h, NVS_KEY_SSID, ssid) == ESP_OK &&
              nvs_set_str(h, NVS_KEY_PASS, pass) == ESP_OK &&
              nvs_commit(h) == ESP_OK;
    nvs_close(h);
    return ok;
}

// Clears the stored credentials. With WIFI_STORAGE_RAM there is nothing else
// to clear -- that is the point of setting it.
static bool creds_erase(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) {
        return false;
    }
    (void)nvs_erase_key(h, NVS_KEY_SSID);
    (void)nvs_erase_key(h, NVS_KEY_PASS);
    const bool ok = nvs_commit(h) == ESP_OK;
    nvs_close(h);
    return ok;
}

// ---------------------------------------------------------------------------
// The AP's own name and password
// ---------------------------------------------------------------------------

static void ap_default_ssid(char *out, size_t out_len)
{
    // The name says the address to open (WIFI_PROV_MDNS_HOST, the host name
    // mDNS answers to), and the MAC suffix keeps two sidekicks in range from
    // reading as one network, which a phone joins and roams between unseen
    // (ap_name.h). The AP's own MAC, so the suffix matches its BSSID.
    uint8_t mac[6] = {0};
    if (esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP) != ESP_OK) {
        ESP_LOGW(TAG, "AP MAC unreadable -- the default name ends 0000");
    }
    ap_name_default(mac, out, out_len);
}

// Fills s_ap_ssid / s_ap_pass from NVS, falling back to the open default. A
// stored pair that the driver would refuse (a password outside 8..63) is
// ignored whole, so a corrupt entry can never leave the AP unable to start.
static void ap_settings_load(void)
{
    char ssid[SSID_MAX + 1] = {0};
    char pass[AP_PASS_MAX + 1] = {0};
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) == ESP_OK) {
        size_t n = sizeof(ssid);
        if (nvs_get_str(h, NVS_KEY_AP_SSID, ssid, &n) != ESP_OK) {
            ssid[0] = '\0';
        }
        n = sizeof(pass);
        if (nvs_get_str(h, NVS_KEY_AP_PASS, pass, &n) != ESP_OK) {
            pass[0] = '\0';
        }
        nvs_close(h);
    }
    const size_t plen = strlen(pass);
    if (plen != 0 && (plen < AP_PASS_MIN || plen > AP_PASS_MAX)) {
        ESP_LOGW(TAG, "Stored AP password has a bad length -- using the defaults");
        ssid[0] = '\0';
        pass[0] = '\0';
    }
    if (ssid[0] == '\0') {
        ap_default_ssid(ssid, sizeof(ssid));
    }
    strcpy(s_ap_ssid, ssid);
    strcpy(s_ap_pass, pass);
}

// Saves a validated name and password. An empty name means the default; the
// default name with no password is stored as no keys at all, which is also
// what a factory reset leaves.
static bool ap_settings_save(const char *ssid, const char *pass)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) {
        return false;
    }
    char def[SSID_MAX + 1];
    ap_default_ssid(def, sizeof(def));
    const bool default_ssid = ssid[0] == '\0' || strcmp(ssid, def) == 0;
    bool ok = true;
    if (default_ssid && pass[0] == '\0') {
        (void)nvs_erase_key(h, NVS_KEY_AP_SSID);
        (void)nvs_erase_key(h, NVS_KEY_AP_PASS);
    } else {
        ok = nvs_set_str(h, NVS_KEY_AP_SSID, default_ssid ? "" : ssid) == ESP_OK &&
             nvs_set_str(h, NVS_KEY_AP_PASS, pass) == ESP_OK;
    }
    ok = ok && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    if (ok) {
        ap_settings_load();
    }
    return ok;
}

// B55: true exactly once per set -- clears the flag itself before returning,
// so a crash-loop or a second boot for any other reason cannot re-force AP
// mode from a stale flag left behind by this call's own failure to run.
static bool force_ap_flag_get_and_clear(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) {
        return false;
    }
    uint8_t flag = 0;
    const bool set = nvs_get_u8(h, NVS_KEY_FORCE_AP, &flag) == ESP_OK && flag != 0;
    if (set) {
        (void)nvs_erase_key(h, NVS_KEY_FORCE_AP);
        (void)nvs_commit(h);
    }
    nvs_close(h);
    return set;
}

// ---------------------------------------------------------------------------
// WiFi events
// ---------------------------------------------------------------------------

static uint8_t s_last_disconnect_reason;
// When a network that was up was lost, for the "back after" line; 0 while up.
static int64_t s_lost_at_us;

// True only while we are deliberately trying to join. The AP runs in APSTA so
// it can scan, and bringing that up fires WIFI_EVENT_STA_START just like a
// real join does -- without this the fallback AP would auto-connect to the
// network that had just failed, retry it forever, and take the radio off
// channel each time while an operator is trying to use the provisioning page.
static bool s_join_active;

// The handful of reasons an operator can actually act on. Anything else falls
// through to the raw code, which is still better than silence.
static const char *disconnect_reason_text(uint8_t reason)
{
    switch (reason) {
    case WIFI_REASON_NO_AP_FOUND:
        // On a 2.4 GHz-only part this is very often a 5 GHz network. An
        // iPhone Personal Hotspot defaults to 5 GHz on recent handsets and
        // needs "Maximize Compatibility" turned on to be visible at all.
        return "network not found (5 GHz? this radio is 2.4 GHz only)";
    case WIFI_REASON_AUTH_FAIL:
    case WIFI_REASON_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
        return "wrong password";
    case WIFI_REASON_AUTH_EXPIRE:
        return "auth expired";
    case WIFI_REASON_BEACON_TIMEOUT:
        return "signal lost";
    default:
        return "see reason code";
    }
}

static void on_wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        if (s_join_active) {
            esp_wifi_connect();
        }
        return;
    }
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *d =
            (const wifi_event_sta_disconnected_t *)data;
        s_last_disconnect_reason = d ? d->reason : 0;
        // A network that was up and went: into the event ring, so /api/events and the app's log show it
        // beside a stall when the console is not attached (docs/architecture/sidekick.md, Tasks and cores).
        if (s_online) {
            s_lost_at_us = esp_timer_get_time();
            char line[PORTA_EVENT_TEXT_MAX + 1];
            snprintf(line, sizeof(line), "SK wifi lost: %s (%u)", disconnect_reason_text(s_last_disconnect_reason),
                     (unsigned)s_last_disconnect_reason);
            host_link_log(line);
        }
        s_online = false;
        if (!s_join_active) {
            return;  // APSTA station side idling alongside the AP; not a join
        }
        // The reason code is the difference between "wrong password" and
        // "that network is not reachable from here", which look identical
        // from the operator's side and have completely different fixes.
        const int max_retry = s_was_online ? RECONNECT_MAX_RETRY : JOIN_MAX_RETRY;
        if (s_retries < max_retry) {
            s_retries++;
            ESP_LOGW(TAG, "Join failed (%s), retry %d/%d",
                     disconnect_reason_text(s_last_disconnect_reason),
                     s_retries, max_retry);
            esp_wifi_connect();
        } else if (s_was_online) {
            // Was up and running, not still doing the initial join -- nothing
            // is waiting on BIT_JOIN_FAIL for this case (try_join()'s own wait
            // returned long ago), so falling back has to be driven from here
            // directly rather than through wifi_prov_start()'s existing
            // fall-through. Same restart-with-force_ap path Forget/Switch-to-
            // AP already use, not a live in-place mode switch -- the network
            // is already unusable at this point, so the brief interruption
            // costs nothing real.
            ESP_LOGE(TAG, "Lost '%s' and could not rejoin after %d tries: %s -- falling back to the AP",
                     s_ssid, max_retry, disconnect_reason_text(s_last_disconnect_reason));
            wifi_prov_enter_ap_and_restart();
        } else {
            ESP_LOGE(TAG, "Join failed after %d tries: %s", max_retry,
                     disconnect_reason_text(s_last_disconnect_reason));
            xEventGroupSetBits(s_events, BIT_JOIN_FAIL);
        }
        return;
    }
    if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STACONNECTED) {
        s_ap_clients++;
        return;
    }
    if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STADISCONNECTED) {
        if (s_ap_clients > 0) {
            s_ap_clients--;
        }
        return;
    }
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *e = (const ip_event_got_ip_t *)data;
        ESP_LOGI(TAG, "Online as " IPSTR " on '%s'", IP2STR(&e->ip_info.ip), s_ssid);
        s_retries = 0;
        s_online = true;
        s_was_online = true;
        if (s_lost_at_us) {
            char line[PORTA_EVENT_TEXT_MAX + 1];
            snprintf(line, sizeof(line), "SK wifi back after %lld ms", (long long)((esp_timer_get_time() - s_lost_at_us) / 1000));
            host_link_log(line);
            s_lost_at_us = 0;
        }
        xEventGroupSetBits(s_events, BIT_GOT_IP);
    }
}

// Scan results are rendered into the form rather than fetched by script: no
// JS means no second request, no JSON parser on the device, and it still works
// in whatever browser a phone opens a captive portal in.
//
// The scan is taken once when the AP comes up and then cached, NOT run per
// request. Scanning in APSTA mode takes the radio off the AP's channel for a
// few hundred ms per channel, which can drop a connected phone — and doing
// that while serving the very page the phone asked for would look like "the
// page doesn't load", which is close to undiagnosable from the operator's
// side. /rescan exists for when the list is genuinely stale, and accepts the
// hiccup deliberately.
#define SCAN_MAX_APS 20
#define SCAN_BUF_LEN 2560

static char s_scan_options[SCAN_BUF_LEN];
static int  s_scan_count;

// HTML-escape into `out`. An SSID is arbitrary bytes chosen by someone else;
// dropping it into a page unescaped is how a neighbour's network name becomes
// script running on the operator's phone.

// Renders <option> rows for the networks in range, strongest first (the
// driver already sorts by RSSI). Returns the number found; 0 means the
// caller should fall back to a plain text field rather than an empty list.
static int render_scan_options(char *out, size_t out_len)
{
    wifi_scan_config_t scan = {.show_hidden = false};
    if (esp_wifi_scan_start(&scan, true) != ESP_OK) {
        ESP_LOGW(TAG, "Scan failed");
        return 0;
    }
    uint16_t found = SCAN_MAX_APS;
    static wifi_ap_record_t records[SCAN_MAX_APS];
    if (esp_wifi_scan_get_ap_records(&found, records) != ESP_OK) {
        return 0;
    }

    size_t w = 0;
    int shown = 0;
    for (uint16_t i = 0; i < found; ++i) {
        const char *ssid = (const char *)records[i].ssid;
        if (ssid[0] == '\0') {
            continue;  // hidden network: nothing useful to show or select
        }
        // Skip duplicates — the same SSID on 2.4 and 5 GHz, or a mesh with
        // several APs, otherwise fills the list with the same name repeatedly.
        bool dup = false;
        for (uint16_t j = 0; j < i; ++j) {
            if (strcmp(ssid, (const char *)records[j].ssid) == 0) {
                dup = true;
                break;
            }
        }
        if (dup) {
            continue;
        }
        char esc[SSID_MAX * 6 + 1];
        if (!web_html_escape(ssid, esc, sizeof(esc))) {
            continue;  // absurdly long SSID; skip it rather than truncate markup
        }
        int n = snprintf(out + w, out_len - w,
                         "<option value=\"%s\">%s%s</option>",
                         esc, esc, records[i].authmode == WIFI_AUTH_OPEN ? " (open)" : "");
        if (n < 0 || (size_t)n >= out_len - w) {
            break;  // page buffer full; show what fitted
        }
        w += n;
        shown++;
    }
    ESP_LOGI(TAG, "Scan: %u found, %d listed", found, shown);
    return shown;
}

// Dropdown value meaning "not in the list". A real network could in principle
// be named this; the consequence is benign, since picking Other and typing the
// same string still joins it.
#define SSID_OTHER "__other__"

// Our own error response instead of httpd_resp_send_err(), which hardcodes
// Content-Type: text/html with no charset -- the same Latin-1 guess that
// mangled the pages above -- and is not overridable, because it sets the type
// itself after the handler has run. Error strings are the easiest place for
// this to go unnoticed: they are written once, seen rarely, and are exactly
// where a non-ASCII character ends up when the text explains something.
//
// Returns ESP_FAIL so the caller keeps the connection-closing behaviour it had
// before. That matters for the "too long" path, which rejects a request whose
// body it has not drained; leaving the socket open would have the remainder
// parsed as the next request.
static esp_err_t send_error(httpd_req_t *req, const char *status, const char *msg)
{
    httpd_resp_set_status(req, status);
    const web_sub_t subs[] = {{.key = "message", .value = msg}};
    web_page_send_file(req, "error.html", subs, 1);
    return ESP_FAIL;
}

// Form fields: httpd_query_key_value() matches the key and leaves percent- and plus-decoding, which a WiFi
// password very much needs, to url_decode() (url_query.h).

// Refresh the cached list. Safe to call with a client connected, but it may
// briefly interrupt them — see the note above.
static void scan_refresh(void)
{
    s_scan_count = render_scan_options(s_scan_options, sizeof(s_scan_options));
}

// The cache goes stale in the obvious way: the AP comes up, then the operator
// turns on their phone hotspot, and the list they see predates it. Field-hit
// on the first bench run. Rescanning while a client is connected risks
// dropping them (APSTA scan takes the radio off channel), so this refreshes
// only while nobody is associated -- which is exactly the window before
// someone opens the page.
static void scan_keepfresh_task(void *arg)
{
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(10000));
        if (!s_ap_active || s_ap_clients > 0) {
            continue;
        }
        scan_refresh();
    }
}

// Resets the main board first and wipes this device only if the board did, so a refusal (no
// link, transmitting) leaves both units as they were. `?logs=1` also deletes the board's QSO
// logs. Then it answers before the reset, as post_forget() does: the format takes the page that
// asked for it, and the restart takes the network it arrived on. Open to both modes -- an
// AP-only unit with the app installed is the usual case for wanting it -- and pairing-guarded
// in both.
static esp_err_t post_factory_reset(httpd_req_t *req)
{
    char query[32];
    char logs_val[4] = {0};
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK) {
        httpd_query_key_value(query, "logs", logs_val, sizeof(logs_val));
    }
    char why[48];
    if (!host_link_factory_reset(logs_val[0] == '1', why, sizeof(why))) {
        char out[96];
        snprintf(out, sizeof(out), "{\"ok\":false,\"why\":\"main board: %s\"}", why);
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, out);
    }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"ok\":true}");
    vTaskDelay(pdMS_TO_TICKS(500));
    wifi_prov_factory_reset_and_restart();
    return ESP_OK;  // not reached
}

static esp_err_t get_rescan(httpd_req_t *req)
{
    scan_refresh();
    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", "/");
    return httpd_resp_send(req, NULL, 0);
}

static esp_err_t get_update(httpd_req_t *req);

static esp_err_t get_form(httpd_req_t *req)
{
    // Static rather than automatic: the options alone are SCAN_BUF_LEN, and
    // the httpd task's stack is 4 KB. Safe because esp_http_server serves from
    // a single task, which is also what lets s_scan_options be shared.
    static char networks[SCAN_BUF_LEN + 384];
    char failure[256] = "";

    if (s_last_disconnect_reason != 0) {
        char why[192];
        if (web_html_escape(disconnect_reason_text(s_last_disconnect_reason), why, sizeof(why))) {
            snprintf(failure, sizeof(failure), "<p class=failure>Last attempt failed: %s.</p>", why);
        }
    }

    if (s_scan_count > 0) {
        // The Other… entry is last in the list because it is the exception:
        // an escape hatch for hidden or out-of-range networks. onchange
        // restored 2026-09-20: the "password field/submit button invisible
        // in Safari" bug that briefly cost this its onchange handler turned
        // out to be unrelated -- a stale CMake-computed embed size (see
        // web_seed_table.h) silently truncating the served page for every
        // client, not this JS. Always-showing the manual field instead had
        // its own real cost: picking a real network left an empty "Network
        // name" field sitting there with no indication whether it mattered.
        snprintf(networks, sizeof(networks),
                 "<label>Network</label><select name=ssid required autofocus "
                 "onchange=\"var b=document.getElementById('oth');"
                 "b.hidden=this.value!='" SSID_OTHER "';"
                 "if(!b.hidden)document.getElementById('othname').focus()\">"
                 "%s"
                 "<option value=\"" SSID_OTHER "\">Other…</option></select>",
                 s_scan_options);
    } else {
        // No scan results: a plain text field, since an empty dropdown would
        // offer the operator a choice of nothing.
        snprintf(networks, sizeof(networks),
                 "<label>Network</label><input name=ssid maxlength=32 required autofocus>");
    }

    // Both are markup assembled here, not operator or scan text: the failure
    // reason is escaped just above, and each SSID in the options is escaped as
    // it is rendered.
    const web_sub_t subs[] = {
        {.key = "failure",  .value = failure,  .already_html = true},
        {.key = "networks", .value = networks, .already_html = true},
    };
    return web_page_send_file(req, "provision.html", subs, 2);
}

static esp_err_t post_provision(httpd_req_t *req)
{
    char body[SSID_MAX + PASS_MAX + 32];
    int received = 0;
    if (req->content_len >= (int)sizeof(body)) {
        return send_error(req, "400 Bad Request", "That form submission was too large.");
    }
    while (received < req->content_len) {
        int r = httpd_req_recv(req, body + received, req->content_len - received);
        if (r <= 0) {
            return ESP_FAIL;
        }
        received += r;
    }
    body[received] = '\0';

    char ssid[SSID_MAX + 1] = {0};
    char pass[PASS_MAX + 1] = {0};
    // A typed name wins over the dropdown: if the operator bothered to type
    // one, the listed network is not the one they want.
    char manual[SSID_MAX + 1] = {0};
    if (httpd_query_key_value(body, "ssid_manual", manual, sizeof(manual)) == ESP_OK) {
        url_decode(manual);
    }
    // The dropdown is the answer unless it says "Other", in which case the
    // revealed box is. When no networks were found at all the form has no
    // dropdown and posts the typed name as `ssid` directly, which lands in the
    // same place.
    char sel[SSID_MAX + 1] = {0};
    if (httpd_query_key_value(body, "ssid", sel, sizeof(sel)) == ESP_OK) {
        url_decode(sel);
    }
    if (sel[0] != '\0' && strcmp(sel, SSID_OTHER) != 0) {
        strncpy(ssid, sel, sizeof(ssid) - 1);
    } else {
        strncpy(ssid, manual, sizeof(ssid) - 1);
    }
    if (ssid[0] == '\0') {
        // Plain text: send_error() escapes its message, so markup here would
        // show as literal tags.
        return send_error(req, "400 Bad Request",
                          "Network required — pick one from the list, or choose "
                          "Other… and type a name.");
    }
    (void)httpd_query_key_value(body, "pass", pass, sizeof(pass));
    url_decode(pass);

    if (!creds_save(ssid, pass)) {
        return send_error(req, "500 Internal Server Error",
                          "Could not store the credentials in flash.");
    }
    ESP_LOGI(TAG, "Stored credentials for '%s'", ssid);

    // Answer before rebooting: the phone is on our AP, and the AP goes away
    // the moment we switch to station mode. Telling the operator what will
    // happen is the difference between "it worked" and "it hung".
    web_page_send_file(req, "saved.html", NULL, 0);

    // Restart rather than switching mode in place: a clean boot re-runs the
    // stored-credentials path, so there is one join path to get right instead
    // of two.
    vTaskDelay(pdMS_TO_TICKS(500));
    esp_restart();
    return ESP_OK;  // not reached
}

static esp_err_t send_ap_config_error(httpd_req_t *req, const char *why)
{
    httpd_resp_set_status(req, "400 Bad Request");
    httpd_resp_set_type(req, "application/json");
    char out[128];
    snprintf(out, sizeof(out), "{\"ok\":false,\"why\":\"%s\"}", why);
    httpd_resp_sendstr(req, out);
    return ESP_OK;
}

// Sets the AP's name and password (row rgg2). Form fields `ssid` and `pass`,
// both optional: an empty name is the default and an empty password is an open
// network. The password travels in the body, never the URL. In AP mode the
// phone is on the network that is about to change, so the answer goes out
// first and the restart follows, as post_forget() does; in station mode the
// values are only saved and the next AP start uses them.
static esp_err_t post_ap_config(httpd_req_t *req)
{
    // Percent-encoding triples the length of a non-ASCII SSID, so the encoded
    // buffers are 3x the decoded maxima.
    char body[(SSID_MAX + AP_PASS_MAX) * 3 + 32];
    if (req->content_len >= (int)sizeof(body)) {
        return send_ap_config_error(req, "That was too long.");
    }
    int received = 0;
    while (received < req->content_len) {
        int r = httpd_req_recv(req, body + received, req->content_len - received);
        if (r <= 0) {
            return ESP_FAIL;
        }
        received += r;
    }
    body[received] = '\0';

    char ssid[SSID_MAX * 3 + 1] = {0};
    char pass[AP_PASS_MAX * 3 + 1] = {0};
    (void)httpd_query_key_value(body, "ssid", ssid, sizeof(ssid));
    (void)httpd_query_key_value(body, "pass", pass, sizeof(pass));
    url_decode(ssid);
    url_decode(pass);
    const size_t ssid_len = strlen(ssid);
    const size_t pass_len = strlen(pass);
    if (ssid_len > SSID_MAX) {
        return send_ap_config_error(req, "The name can be at most 32 bytes.");
    }
    if (pass_len != 0 && (pass_len < AP_PASS_MIN || pass_len > AP_PASS_MAX)) {
        return send_ap_config_error(req, "The password must be 8 to 63 characters, or empty for an open network.");
    }
    if (!ap_settings_save(ssid, pass)) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"ok\":false,\"why\":\"Could not store the settings in flash.\"}");
        return ESP_OK;
    }
    ESP_LOGW(TAG, "AP set to '%s' (%s)", s_ap_ssid, s_ap_pass[0] ? "WPA2" : "open");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, s_ap_active ? "{\"ok\":true,\"restart\":true}"
                                        : "{\"ok\":true,\"restart\":false}");
    if (s_ap_active) {
        vTaskDelay(pdMS_TO_TICKS(500));
        esp_restart();
    }
    return ESP_OK;
}

// Log misses in both modes. Without this, a wrong path is silent on USB.
static esp_err_t log_not_found(httpd_req_t *req, httpd_err_code_t err)
{
    (void)err;
    ESP_LOGI(TAG, "%s %s -> 404",
             req->method == HTTP_GET ? "GET" :
             req->method == HTTP_POST ? "POST" :
             req->method == HTTP_PUT ? "PUT" : "?",
             req->uri ? req->uri : "");
    httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Not found");
    return ESP_FAIL;
}

static void httpd_start_provisioning(void)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    // A full server closes only a connection that has gone quiet (http_worker_room_start()); its own purge only
    // when that check could not be had.
    cfg.lru_purge_enable = !http_worker_room_ready();
    cfg.max_open_sockets = HTTP_OPEN_SOCKETS;
    // Match the compile-time pairing slot table (pairing_http_cap.h).
    cfg.max_uri_handlers = PAIRING_HTTP_MAX_ROUTES_AP;
    // Crashed with a stack overflow in the field 2026-09-20 without this, when
    // AP mode gained the routes httpd_start_status() has: the same stack as
    // there (see its comment).
    cfg.stack_size = 8192;
    // Each connection's replies keep a send deadline, whichever task sends them (http_worker.h).
    cfg.open_fn = http_worker_session_open;
    cfg.uri_match_fn = httpd_uri_match_wildcard;
    if (httpd_start(&s_httpd, &cfg) != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start failed");
        return;
    }
    http_worker_room_start(s_httpd);
    static const httpd_uri_t form = {
        .uri = "/", .method = HTTP_GET, .handler = get_form,
    };
    static const httpd_uri_t provision = {
        .uri = "/provision", .method = HTTP_POST, .handler = post_provision,
    };
    static const httpd_uri_t rescan = {
        .uri = "/rescan", .method = HTTP_GET, .handler = get_rescan,
    };
    static const httpd_uri_t update = {
        .uri = "/update", .method = HTTP_GET, .handler = get_update,
    };
    static const httpd_uri_t factory_reset = {
        .uri = "/factory-reset", .method = HTTP_POST, .handler = post_factory_reset,
    };
    static const httpd_uri_t ap_config = {
        .uri = "/ap-config", .method = HTTP_POST, .handler = post_ap_config,
    };
    // The form, a rescan and /update are open: they change nothing stored
    // (/update only serves its page; the update it starts goes through the
    // token-guarded POST /api/fw/start). Saving
    // credentials is a config write, so it needs the token like every other
    // write (docs/architecture/system.md (Who may key the transmitter)). There is no chicken-and-egg:
    // pairing_http_init() mints the token on first boot, before any route is
    // registered, and the button discloses it here as anywhere. Being in radio
    // range is no gate -- this AP is open, and it is how the station runs in
    // the field (docs/architecture/system.md (Constraints)), not only a setup step. provision.html waits
    // for the button before it enables Save.
    const struct {
        const httpd_uri_t *uri;
        pairing_policy_t policy;
    } core[] = {
        { &form, PAIRING_OPEN },
        { &rescan, PAIRING_OPEN },
        { &update, PAIRING_OPEN },
        { &provision, PAIRING_REQUIRED },
        { &factory_reset, PAIRING_REQUIRED },
        { &ap_config, PAIRING_REQUIRED },
    };
    _Static_assert(sizeof(core) / sizeof(core[0]) == PAIRING_ROUTES_WIFI_PROV_AP_CORE,
                   "AP core route count");
    for (size_t i = 0; i < sizeof(core) / sizeof(core[0]); ++i) {
        pairing_http_register(s_httpd, core[i].uri, core[i].policy);
    }
    pairing_http_register_disclosure(s_httpd);
    // B55 (docs/architecture/system.md (Constraints)): AP mode is a real operating mode now, not only a
    // bootstrap-to-provisioning state, so it registers the same application
    // routes station mode does -- each module applies its own per-route
    // policy (pairing_http.h).
    host_link_register_uris(s_httpd);
    fw_update_register(s_httpd);
    tx_stall_register(s_httpd);
    // Same error handler and static route station mode uses -- a missing
    // file 404s plainly, same in both modes now. B74 follow-up, 2026-09-21:
    // no more captive-portal redirect-on-miss here (removed with the rest of
    // the captive-portal logic, see the removed configure_ap_dhcp() and
    // the removed s_captive_satisfied machinery) -- it never reliably
    // resolved to "Done" on iOS regardless of the DHCP option 114 experiment,
    // and the AP's own SSID (micro-ft8.local) already tells the operator
    // exactly where to navigate manually.
    httpd_register_err_handler(s_httpd, HTTPD_404_NOT_FOUND, log_not_found);
    // Static GET /* last so exact /api/... routes win.
    app_serve_register(s_httpd);
}

// Advertised in both modes. On the provisioning AP it is a convenience next to
// the captive portal; once joined it is the only way to reach the sidekick
// without hunting for a DHCP lease.
static void mdns_bring_up(void)
{
    static bool started = false;
    if (started) {
        return;  // mdns_init() twice is an error, and both modes call this
    }
    if (mdns_init() != ESP_OK) {
        ESP_LOGW(TAG, "mDNS init failed");
        return;
    }
    started = true;
    mdns_hostname_set(WIFI_PROV_MDNS_HOST);
    mdns_instance_name_set(MICROFT8_APP_NAME);
    // Advertising the service as well as the hostname is what makes the device
    // show up in network browsers, not just resolve when you already know the
    // name.
    mdns_service_add(NULL, "_http", "_tcp", 80, NULL, 0);
    ESP_LOGI(TAG, "mDNS: http://" WIFI_PROV_MDNS_HOST ".local/");
}

// ---------------------------------------------------------------------------
// Station-mode status page
// ---------------------------------------------------------------------------

// Two largest non-zero units (days/hours, hours/minutes, minutes/seconds, or
// bare seconds) -- same coarse "how long" shape as the app's own fmtAgo/
// fmtDuration (webapp/app/app.html), so uptime here and "ago" there read the
// same way to an operator.
static void format_uptime(int64_t total_seconds, char *buf, size_t buf_len)
{
    if (total_seconds < 0) {
        total_seconds = 0;
    }
    int64_t days = total_seconds / 86400;
    int64_t hours = (total_seconds / 3600) % 24;
    int64_t mins = (total_seconds / 60) % 60;
    int64_t secs = total_seconds % 60;
    if (days > 0) {
        snprintf(buf, buf_len, "%lldd %lldh", (long long)days, (long long)hours);
    } else if (hours > 0) {
        snprintf(buf, buf_len, "%lldh %lldm", (long long)hours, (long long)mins);
    } else if (mins > 0) {
        snprintf(buf, buf_len, "%lldm %llds", (long long)mins, (long long)secs);
    } else {
        snprintf(buf, buf_len, "%llds", (long long)secs);
    }
}

// status.html is retired: the network info and actions it held (SSID, IP,
// firmware, uptime, Forget WiFi, Enter AP mode) now live
// in app.html's Settings > Network section -- same design system, same
// pairing gate, one app instead of a second bespoke unstyled page. "/" in
// station mode just hands off to the app -- Operate (the default view), not
// straight into Settings; landing on the app's main screen is the more
// useful default for a bare "/" visit than jumping into a settings page
// (operator call, 2026-09-21). app.html's own #network hash deep-link still
// works for anything that wants to link straight to Settings > Network.
static esp_err_t get_root_redirect(httpd_req_t *req)
{
    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", "/app.html");
    return httpd_resp_send(req, NULL, 0);
}

static esp_err_t get_update(httpd_req_t *req)
{
    return web_page_send_file(req, "update.html", NULL, 0);
}

static esp_err_t post_forget(httpd_req_t *req)
{
    // Called by fetch() now rather than a form submit, so the page draws its
    // own confirmation and this only has to answer before the restart.
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"ok\":true}");
    vTaskDelay(pdMS_TO_TICKS(500));
    wifi_prov_forget_and_restart();
    return ESP_OK;  // not reached
}

// B55: deliberate operator entry into AP mode from the station status page.
// Same "answer before the restart" reasoning as post_forget() -- the network
// this request arrived on is about to go away for the sidekick either way.
static esp_err_t post_ap_mode(httpd_req_t *req)
{
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"ok\":true}");
    vTaskDelay(pdMS_TO_TICKS(500));
    wifi_prov_enter_ap_and_restart();
    return ESP_OK;  // not reached
}

static void httpd_start_status(void)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    // A full server closes only a connection that has gone quiet (http_worker_room_start()); its own purge only
    // when that check could not be had.
    cfg.lru_purge_enable = !http_worker_room_ready();
    cfg.max_open_sockets = HTTP_OPEN_SOCKETS;
    // Capacity tracks pairing_http_cap.h (station sum). The handlers need
    // headroom above the IDF default 4 KB stack: the bundle API's, since
    // deleted, blew it (manifest + mbedtls + VFS). Not measured without them,
    // so left at 8 KB.
    cfg.max_uri_handlers = PAIRING_HTTP_MAX_ROUTES_STATION;
    cfg.stack_size = 8192;
    // Each connection's replies keep a send deadline, whichever task sends them (http_worker.h).
    cfg.open_fn = http_worker_session_open;
    cfg.uri_match_fn = httpd_uri_match_wildcard;
    if (httpd_start(&s_httpd, &cfg) != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start failed");
        return;
    }
    http_worker_room_start(s_httpd);
    static const httpd_uri_t root = {
        .uri = "/", .method = HTTP_GET, .handler = get_root_redirect,
    };
    static const httpd_uri_t update = {
        .uri = "/update", .method = HTTP_GET, .handler = get_update,
    };
    static const httpd_uri_t forget = {
        .uri = "/forget", .method = HTTP_POST, .handler = post_forget,
    };
    static const httpd_uri_t ap_mode = {
        .uri = "/ap-mode", .method = HTTP_POST, .handler = post_ap_mode,
    };
    static const httpd_uri_t factory_reset = {
        .uri = "/factory-reset", .method = HTTP_POST, .handler = post_factory_reset,
    };
    static const httpd_uri_t ap_config = {
        .uri = "/ap-config", .method = HTTP_POST, .handler = post_ap_config,
    };
    // The redirect is a plain GET, open on principle (it hands off to app.html's
    // own reads, which are open the same way). Forget and ap-mode both tear
    // down the working network the operator is reachable on, so both are the
    // clearest case of a write that needs authorizing.
    const struct {
        const httpd_uri_t *uri;
        pairing_policy_t policy;
    } core[] = {
        { &root, PAIRING_OPEN },
        { &update, PAIRING_OPEN },
        { &forget, PAIRING_REQUIRED },
        { &ap_mode, PAIRING_REQUIRED },
        { &factory_reset, PAIRING_REQUIRED },
        { &ap_config, PAIRING_REQUIRED },
    };
    _Static_assert(sizeof(core) / sizeof(core[0]) == PAIRING_ROUTES_WIFI_PROV_STATION_CORE,
                   "station core route count");
    for (size_t i = 0; i < sizeof(core) / sizeof(core[0]); ++i) {
        pairing_http_register(s_httpd, core[i].uri, core[i].policy);
    }
    pairing_http_register_disclosure(s_httpd);
    // Same application routes httpd_start_provisioning() now registers for AP
    // mode (B55, docs/architecture/system.md (Constraints)) -- kept as a separate, near-duplicate block
    // rather than factored out, because the two modes' *core* three routes
    // and open/guarded policy genuinely differ and a shared helper would just
    // hide that at a call site instead of removing it.
    host_link_register_uris(s_httpd);
    fw_update_register(s_httpd);
    tx_stall_register(s_httpd);
    // Static GET /* last so exact /api/... routes win.
    app_serve_register(s_httpd);
    httpd_register_err_handler(s_httpd, HTTPD_404_NOT_FOUND, log_not_found);
}

// ---------------------------------------------------------------------------
// Modes
// ---------------------------------------------------------------------------

static void start_ap(void)
{
    const char *ssid = s_ap_ssid;

    ensure_ap_netif();
    wifi_config_t cfg = {0};
    strncpy((char *)cfg.ap.ssid, ssid, sizeof(cfg.ap.ssid));
    cfg.ap.ssid_len = strlen(ssid);
    // Eight, not two: an operator's phone brings its watch, and an iPad or Mac on the same iCloud account would join
    // too, each holding a place while silent; with two places a phone and its watch locked a laptop out
    // (2026-11-18). A joined client costs about 1.2 KB of heap, and what clients' HTTP traffic can hold is bounded
    // by TCP slots, not by clients (CONFIG_LWIP_TCP_SND_BUF_DEFAULT, sdkconfig.defaults).
    cfg.ap.max_connection = 8;
    // Open unless the operator set a password (row rgg2). A fixed password
    // shipped in a public repo would be the appearance of security, not
    // security, so the default stays open and a password is the operator's own.
    // An open AP is what a phone with no internet offers to join, which is
    // the reason to set one at a park.
    if (s_ap_pass[0] != '\0') {
        strncpy((char *)cfg.ap.password, s_ap_pass, sizeof(cfg.ap.password));
        cfg.ap.authmode = WIFI_AUTH_WPA2_PSK;
    } else {
        cfg.ap.authmode = WIFI_AUTH_OPEN;
    }

    // APSTA, not AP: scanning requires a station interface, and in plain AP
    // mode esp_wifi_scan_start() fails. The station side stays unconnected —
    // it exists so the provisioning page can list what is in range.
    ensure_sta_netif();
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &cfg));
    // 20 MHz, not IDF's 40: on 2.4 GHz a 40 MHz AP spans two of the three channels that do not overlap, crowding
    // every network near a club station or a field day, and phones join at 20 MHz on 2.4 GHz anyway (an iPhone
    // and its watch did, offered 40; 2026-11-18). The sidekick's pages need nothing like 20 MHz's rate. Before
    // esp_wifi_start(), so the first beacon says so; a failure leaves IDF's default, which still serves.
    const esp_err_t bw = esp_wifi_set_bandwidth(WIFI_IF_AP, WIFI_BW_HT20);
    if (bw != ESP_OK) {
        ESP_LOGW(TAG, "AP bandwidth not set to 20 MHz: %s", esp_err_to_name(bw));
    }
    ESP_ERROR_CHECK(esp_wifi_start());
    // Modem sleep (the default) is a known trigger for CCMP replay-detection
    // and block-ack churn on some APs/clients -- the radio goes quiet between
    // beacons, and the wake transition can desync replay-counter tracking.
    // This board has no battery reason to sleep the radio (USB powered),
    // so there is no cost to paying for reliability instead. Must come after
    // esp_wifi_start(), not esp_wifi_init() -- the driver requires it.
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));

    s_join_active = false;
    s_ap_active = true;
    // No captive portal: no DHCP option 114, no DNS-hijack server. It never
    // reliably resolved to "Done" on iOS, and "captive, unauthenticated"
    // fought the phone's cellular route. The lease is address-only
    // (ap_lease_local_only()). An operator navigates to micro-ft8.local
    // manually -- the AP's own SSID already says exactly that.
    mdns_bring_up();
    // Scan now, while nothing is connected: the off-channel time cannot drop
    // a client that has not arrived yet.
    scan_refresh();
    httpd_start_provisioning();
    xTaskCreate(scan_keepfresh_task, "scan_fresh", 3072, NULL, 3, NULL);
    ESP_LOGW(TAG, "Provisioning AP '%s' (%s) up — open http://192.168.4.1/", ssid,
             s_ap_pass[0] ? "WPA2" : "open");
}

static bool try_join(const char *ssid, const char *pass)
{
    ensure_sta_netif();
    wifi_config_t cfg = {0};
    strncpy((char *)cfg.sta.ssid, ssid, sizeof(cfg.sta.ssid));
    strncpy((char *)cfg.sta.password, pass, sizeof(cfg.sta.password));
    // The strongest access point of that name, not the first one a scan meets, which is the driver's default
    // (a fast scan): on a mesh of three nodes it joined the one a floor away at -88 dBm with one in the same
    // room, and nothing moves it afterwards (2026-12-10; docs/architecture/sidekick.md, The access point). A scan of every
    // channel makes the join two or three seconds longer.
    cfg.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    cfg.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &cfg));

    // Before esp_wifi_start(), not after. Starting the driver posts
    // WIFI_EVENT_STA_START, and the event loop dispatches it from its own
    // higher-priority task -- which can run before this one reaches the next
    // statement. The STA_START handler only calls esp_wifi_connect() when this
    // flag is set (that gate is what stops the fallback AP's station side
    // re-attacking a network that already refused it), so setting it late lost
    // the race: no association was ever started, no event ever arrived, and
    // the wait below sat forever with nothing in the log after "Joining".
    s_join_active = true;
    ESP_ERROR_CHECK(esp_wifi_start());
    // See the AP path's comment above -- same fix, station side. This is the
    // mode a field sidekick actually runs in day to day.
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));

    ESP_LOGI(TAG, "Joining '%s'...", ssid);
    EventBits_t bits = xEventGroupWaitBits(s_events, BIT_GOT_IP | BIT_JOIN_FAIL,
                                           pdFALSE, pdFALSE,
                                           pdMS_TO_TICKS(JOIN_TIMEOUT_MS));
    const bool joined = (bits & BIT_GOT_IP) != 0;
    if (!joined) {
        if (bits == 0) {
            ESP_LOGE(TAG, "Join timed out after %d s with no result",
                     JOIN_TIMEOUT_MS / 1000);
        }
        s_join_active = false;  // stop the handler re-arming behind us
    }
    return joined;
}

void wifi_prov_start(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    ap_settings_load();

    // After NVS and before any route is registered: the token is read from
    // NVS, and pairing_http_register() is what installs the guard. Not
    // ESP_ERROR_CHECK'd -- a sidekick that cannot mint a token should still
    // come up serving decodes, which are open anyway, and refuse writes.
    if (pairing_http_init() != ESP_OK) {
        ESP_LOGE(TAG, "Pairing unavailable — every guarded route will refuse");
    }
    fw_update_init();

    // Before any HTTP handler: the app and the bootstrap pages are served from this image
    // (docs/architecture/sidekick.md (Web root)).
    app_serve_init();

    s_events = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));

    // One copy of the credentials, and it is ours. The driver defaults to
    // WIFI_STORAGE_FLASH, which quietly persists whatever is handed to
    // esp_wifi_set_config() into its own nvs.net80211 namespace -- a second
    // store this module neither writes nor clears. That makes "forget the
    // network" unimplementable by design: clearing the sidekick keys would
    // leave the driver's copy behind and the device would keep reconnecting
    // to a network it had just been told to forget. RAM storage makes
    // creds_load()/creds_save() the single source of truth.
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                        &on_wifi_event, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                                        &on_wifi_event, NULL, NULL));

    // B55: a deliberate operator request (the station status page's "Enter AP
    // mode" button, POST /ap-mode) goes straight to the AP, skipping
    // try_join() entirely -- this is not the join-failed fallback below, and
    // must not be confused with it. Credentials are kept, not erased: the
    // portal's own WiFi-join form is already a complete way back to station
    // mode with no separate "undo" path needed.
    if (force_ap_flag_get_and_clear()) {
        ESP_LOGW(TAG, "AP mode requested by operator — skipping station join");
        start_ap();
        return;
    }

    char ssid[SSID_MAX + 1] = {0};
    char pass[PASS_MAX + 1] = {0};
    if (creds_load(ssid, sizeof(ssid), pass, sizeof(pass))) {
        strncpy(s_ssid, ssid, sizeof(s_ssid) - 1);
        if (try_join(ssid, pass)) {
            // Joined: serve the status page so the operator can see what it
            // connected to and change their mind, without a serial console.
            mdns_bring_up();
            httpd_start_status();
            return;
        }
        // Stored credentials that no longer work (moved, password changed).
        // Fall through to the AP rather than looping: the operator needs a way
        // back in, and it is the same way they got in the first time.
        ESP_LOGW(TAG, "Stored credentials did not work — falling back to the AP");
        s_ssid[0] = '\0';
        esp_wifi_stop();
    } else {
        ESP_LOGI(TAG, "No stored credentials");
    }
    start_ap();
}

bool wifi_prov_is_online(void) { return s_online; }

bool wifi_prov_gateway(uint32_t *out)
{
    esp_netif_ip_info_t ip;
    if (!s_online || !s_netif_sta || esp_netif_get_ip_info(s_netif_sta, &ip) != ESP_OK || ip.gw.addr == 0) {
        return false;
    }
    *out = ip.gw.addr;
    return true;
}

void wifi_prov_rejoin(void)
{
    if (s_online) {
        esp_wifi_disconnect();
    }
}

// On a weak access point, every WIFI_MOVE_CHECK_S seconds: look for a stronger one of the same network, and
// leave for it (wifi_move.h; docs/architecture/sidekick.md, The access point). Leaving is a disconnect: the
// handler above rejoins, and the join takes the strongest (try_join()). Blocks for the scan, a few seconds,
// so it is the main loop's to call, and only a weak link ever pays it. Not during a firmware update, whose
// download a move would cut.
void wifi_prov_weak_link_tick(void)
{
    static wifi_move_t      move;
    static wifi_ap_record_t heard[8];
    wifi_ap_record_t        ap = {0};
    const bool joined = !s_ap_active && s_online && esp_wifi_sta_get_ap_info(&ap) == ESP_OK;
    if (!wifi_move_tick(&move, joined, ap.rssi) || fw_update_busy()) {
        return;
    }
    wifi_scan_config_t scan = {0};
    scan.ssid = (uint8_t *)s_ssid;
    uint16_t n = sizeof(heard) / sizeof(heard[0]);
    if (esp_wifi_scan_start(&scan, true) != ESP_OK || esp_wifi_scan_get_ap_records(&n, heard) != ESP_OK) {
        return;
    }
    const wifi_ap_record_t *best = NULL;
    for (uint16_t i = 0; i < n; ++i) {
        if (memcmp(heard[i].bssid, ap.bssid, sizeof(ap.bssid)) != 0 && (!best || heard[i].rssi > best->rssi)) {
            best = &heard[i];
        }
    }
    if (!best || !wifi_move_better(ap.rssi, best->rssi)) {
        ESP_LOGI(TAG, "Weak link (%d dBm) and nothing stronger of '%s' heard", (int)ap.rssi, s_ssid);
        return;
    }
    char line[PORTA_EVENT_TEXT_MAX + 1];
    snprintf(line, sizeof(line), "SK wifi move: %d dBm here, %02x:%02x:%02x:%02x:%02x:%02x at %d", (int)ap.rssi,
             best->bssid[0], best->bssid[1], best->bssid[2], best->bssid[3], best->bssid[4], best->bssid[5],
             (int)best->rssi);
    host_link_log(line);
    ESP_LOGW(TAG, "%s", line);
    esp_wifi_disconnect();
}

httpd_handle_t wifi_prov_httpd(void) { return s_httpd; }
const char *wifi_prov_ssid(void) { return s_ssid; }
bool wifi_prov_ap_active(void) { return s_ap_active; }
int wifi_prov_ap_reset_hold(void) { return s_ap_reset_hold; }
void wifi_prov_set_ap_reset_hold(int secs) { s_ap_reset_hold = secs; }
const char *wifi_prov_ap_ssid(void) { return s_ap_ssid; }
const char *wifi_prov_ap_default_ssid(void)
{
    static char def[SSID_MAX + 1];
    if (def[0] == '\0') {
        ap_default_ssid(def, sizeof(def));
    }
    return def;
}
bool wifi_prov_ap_secured(void) { return s_ap_pass[0] != '\0'; }

const char *wifi_prov_network_name(void)
{
    if (s_ap_active) {
        return s_ap_ssid;
    }
    return s_ssid[0] ? s_ssid : "(unknown)";
}

const char *wifi_prov_ip_str(void)
{
    static char buf[16];
    esp_netif_ip_info_t ip = {0};
    esp_netif_t *netif = s_ap_active ? s_netif_ap : s_netif_sta;
    if (netif) {
        esp_netif_get_ip_info(netif, &ip);
    }
    snprintf(buf, sizeof(buf), IPSTR, IP2STR(&ip.ip));
    return buf;
}

const char *wifi_prov_uptime_str(void)
{
    static char buf[24];
    format_uptime(esp_timer_get_time() / 1000000, buf, sizeof(buf));
    return buf;
}

bool wifi_prov_link(wifi_prov_link_t *out)
{
    wifi_ap_record_t ap = {0};
    memset(out, 0, sizeof(*out));
    if (s_ap_active || !s_online || esp_wifi_sta_get_ap_info(&ap) != ESP_OK) {
        return false;
    }
    out->rssi = ap.rssi;
    out->channel = ap.primary;
    memcpy(out->bssid, ap.bssid, sizeof(out->bssid));
    return true;
}

void wifi_prov_link_strs(wifi_prov_link_strs_t *out)
{
    wifi_prov_link_t link;
    memset(out, 0, sizeof(*out));
    if (wifi_prov_link(&link)) {
        snprintf(out->rssi, sizeof(out->rssi), "%d", (int)link.rssi);
        snprintf(out->channel, sizeof(out->channel), "%u", (unsigned)link.channel);
        snprintf(out->bssid, sizeof(out->bssid), "%02x:%02x:%02x:%02x:%02x:%02x", link.bssid[0], link.bssid[1],
                 link.bssid[2], link.bssid[3], link.bssid[4], link.bssid[5]);
    }
}

const char *wifi_prov_fw_version(void)
{
    const esp_app_desc_t *desc = esp_app_get_description();
    return desc ? desc->version : "?";
}

void wifi_prov_forget_and_restart(void)
{
    if (creds_erase()) {
        ESP_LOGW(TAG, "Credentials forgotten — restarting into provisioning");
    } else {
        ESP_LOGE(TAG, "Could not clear credentials");
    }
    vTaskDelay(pdMS_TO_TICKS(200));
    esp_restart();
}

void wifi_prov_factory_reset_and_restart(void)
{
    // Restarted whatever the erase does: a half-reset unit is still better off
    // restarted than left running with a stale token.
    nvs_handle_t h;
    bool nvs_ok = false;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) == ESP_OK) {
        nvs_ok = nvs_erase_all(h) == ESP_OK && nvs_commit(h) == ESP_OK;
        nvs_close(h);
    }
    // A new unit serves its image's app, not one pushed from the bench.
    app_serve_drop_push();
    if (nvs_ok) {
        ESP_LOGW(TAG, "Factory reset done -- restarting as a fresh unit");
    } else {
        ESP_LOGE(TAG, "Factory reset incomplete (settings FAILED) -- restarting anyway");
    }
    vTaskDelay(pdMS_TO_TICKS(200));
    esp_restart();
}

void wifi_prov_enter_ap_and_restart(void)
{
    nvs_handle_t h;
    bool ok = false;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) == ESP_OK) {
        ok = nvs_set_u8(h, NVS_KEY_FORCE_AP, 1) == ESP_OK && nvs_commit(h) == ESP_OK;
        nvs_close(h);
    }
    if (ok) {
        ESP_LOGW(TAG, "AP mode requested — restarting");
    } else {
        ESP_LOGE(TAG, "Could not set AP-mode flag — restarting anyway, will retry station join");
    }
    vTaskDelay(pdMS_TO_TICKS(200));
    esp_restart();
}

void wifi_prov_ap_reset_and_restart(void)
{
    nvs_handle_t h;
    bool ok = false;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) == ESP_OK) {
        (void)nvs_erase_key(h, NVS_KEY_AP_SSID);
        (void)nvs_erase_key(h, NVS_KEY_AP_PASS);
        ok = nvs_commit(h) == ESP_OK;
        nvs_close(h);
    }
    if (ok) {
        ESP_LOGW(TAG, "AP name and password reset to the defaults -- restarting");
    } else {
        ESP_LOGE(TAG, "Could not reset the AP name and password -- restarting anyway");
    }
    vTaskDelay(pdMS_TO_TICKS(200));
    esp_restart();
}
