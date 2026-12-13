#pragma once

#include "esp_http_server.h"

// ============================================================================
// wifi_prov.h — WiFi bring-up and SoftAP credential provisioning.
//
// The sidekick joins a network so the phone can reach it, and so it can
// download its own firmware (docs/architecture/sidekick.md, Firmware updates:
// plain HTTP, hash-checked, not yet built). A factory part has no credentials and the main board cannot supply them
// (that would need station settings and menu space that does not exist), so
// the sidekick provisions itself through the browser UI it has to serve
// anyway.
//
// Boot sequence:
//   1. an operator-forced AP-mode flag is set (see wifi_prov_enter_ap_and_
//      restart(), below) -> clear the flag and raise the AP directly,
//      skipping station join entirely
//   2. credentials in NVS -> try to join, retry a few times
//   3. no credentials, or the join fails -> raise the SoftAP (open unless the
//      operator set a password, wifi_prov_ap_ssid())
//   4. form submitted -> store to NVS, try to join, report the result
//
// B55 (docs/architecture/system.md (Constraints)): the AP raised by steps 1 or 3 is a real operating mode,
// not only a bootstrap state -- it serves the full application (app.html,
// /api/...) alongside the credential form at http://192.168.4.1/
// (provision.html), which now links to both rather than only the form. The
// AP is reachable on purpose, not only by accident of no credentials being
// set. B74 follow-up (2026-09-21): there is no auto-popping OS captive-
// portal sign-in sheet any more -- that mechanism (DHCP option 114, a DNS-
// hijack server, and a "resolve to Done" probe-response dance)
// never reliably resolved to "Done" on iOS regardless of tuning, and was the
// actual source of the cellular-retention trade-off this file used to fight
// over DHCP options. An operator navigates to http://micro-ft8.local/
// manually -- the AP's own SSID already says exactly that.
//
// The PORTA beacon is independent of all of this and keeps running throughout
// (different peripheral, different task) — a sidekick with no WiFi is still a
// working companion, just not a self-updating one.
// ============================================================================

#include <stdbool.h>

// Brings up NVS, netif, the event loop and WiFi, then runs the sequence above.
// Returns once the outcome is settled: either joined, or the AP is up and
// serving. Never blocks forever — a failed join falls back to the AP rather
// than retrying indefinitely.
void wifi_prov_start(void);

// True once an IP has been obtained on the station interface.
// The web server, or NULL before it starts: for the held check (http_worker_watch()).
httpd_handle_t wifi_prov_httpd(void);

bool wifi_prov_is_online(void);

// Once a second, from the main loop: on a weak access point, now and then looks for a stronger one of the
// same network and moves to it (wifi_move.h). The look blocks for a scan, a few seconds.
void wifi_prov_weak_link_tick(void);

// SSID currently joined, or "" when offline. Points at static storage.
const char* wifi_prov_ssid(void);

// True while the provisioning AP is up.
bool wifi_prov_ap_active(void);

// The AP's saved name (the default unless the operator set one) and whether it has a WPA2 password. The password itself is never
// readable: no route returns it. Both are valid in station mode too, where
// they say what the AP will be the next time it comes up. Row rgg2.
const char *wifi_prov_ap_ssid(void);
bool wifi_prov_ap_secured(void);
// The name the AP takes when the operator has set none: `micro-ft8.local` and
// this unit's MAC suffix (ap_name.h). The app quotes it where a reset brings it back.
const char *wifi_prov_ap_default_ssid(void);

// Seconds the sidekick button has been held toward the AP reset, 0 when it is
// not held. The events reply carries it so the page can show a card while the
// hold runs. main.c writes it; wifi_prov_ap_reset_and_restart() ends it.
int wifi_prov_ap_reset_hold(void);
// How long the button must be held, in seconds. The events reply carries it
// as `hold_of`, so the page's "N of M" never has its own copy. Long enough to
// read the card that appears while holding.
#define WIFI_PROV_AP_RESET_HOLD_SECS 10
void wifi_prov_set_ap_reset_hold(int secs);

// Erases the saved AP name and password (back to the default name, open) and
// restarts. Does not return. For the sidekick button's long hold: the way back
// in when the password is forgotten, which needs no WiFi.
void wifi_prov_ap_reset_and_restart(void);

// Whichever-mode-is-actually-active network facts, surfaced through
// /api/config (host_link.c) for app.html's Settings > Network section --
// retired from the old status.html, which read this same state directly.
// Each points at static storage, recomputed on every call.
const char *wifi_prov_network_name(void);  // joined SSID, or the AP's own SSID
const char *wifi_prov_ip_str(void);        // station IP, or the AP gateway IP
const char *wifi_prov_uptime_str(void);    // "3h 12m", same shape as app.html's fmtAgo
const char *wifi_prov_fw_version(void);    // exact git SHA + dirty flag (PROJECT_VER)

// The station link as the WiFi driver holds it now: the access point's signal, its channel and which
// access point it is. Nothing else says whether a slow sidekick has a weak link or a stuck driver
// (docs/architecture/sidekick.md, Tasks and cores). False, and `out` all zero, while not joined to a
// network: in AP mode, or between a loss and the rejoin.
typedef struct {
    int8_t  rssi;     // dBm
    uint8_t channel;  // primary channel
    uint8_t bssid[6];
} wifi_prov_link_t;
bool wifi_prov_link(wifi_prov_link_t *out);
// The same as text, for the alive line and /api/config: "-69", "11" and "aa:bb:cc:dd:ee:ff", each
// empty while not joined. Into the caller's storage: the main loop and a worker both ask.
typedef struct {
    char rssi[8];
    char channel[8];
    char bssid[18];
} wifi_prov_link_strs_t;
void wifi_prov_link_strs(wifi_prov_link_strs_t *out);

// The joined network's gateway, as a network-order IPv4 address. False while not joined or with none.
bool wifi_prov_gateway(uint32_t *out);
// Leaves the access point; the join's own handler then joins again, as after any loss. For the watch that
// finds nothing the sidekick sends is leaving (gw_probe.c). Nothing while not joined.
void wifi_prov_rejoin(void);

// Hostname the sidekick answers to over mDNS, in both AP and station mode:
// http://micro-ft8.local/ . Without it the operator has to read an IP off a
// serial console -- which is precisely the console the finished product will
// not have attached.
#define WIFI_PROV_MDNS_HOST "micro-ft8"

// Forget the stored network and restart into provisioning. Does not return.
//
// Credentials live in exactly one place -- this module's NVS keys -- because
// wifi_prov_start() puts the driver in WIFI_STORAGE_RAM. Without that the
// driver keeps its own copy in nvs.net80211, and a "forget" clearing only our
// keys would leave the device reconnecting to the network it was told to
// forget.
void wifi_prov_forget_and_restart(void);

// Returns the sidekick to a fresh-from-flash state and restarts. Does not
// return. Erases everything stored in the "sidekick" NVS namespace (WiFi
// credentials, the AP-mode flag, the pairing token) and drops a bench push,
// so it serves its image's app. Every browser that had paired must pair
// again. The main board's own settings are not touched.
void wifi_prov_factory_reset_and_restart(void);

// Deliberately switch into AP mode and restart. Does not return.
//
// Unlike wifi_prov_forget_and_restart(), this does not erase the stored
// credentials -- an operator using this from the station status page still
// wants to be able to rejoin the same network later, which the portal's
// existing WiFi-join form already does with no extra code needed. One-shot
// NVS flag (see wifi_prov.c's NVS_KEY_FORCE_AP), consumed at the top of the
// next wifi_prov_start().
void wifi_prov_enter_ap_and_restart(void);
