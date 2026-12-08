#include "radio_identity.h"

#include <cstdio>
#include <cstring>

#include "esp_log.h"
#include "hl2_transport.h"
#include "radio_control.h"
#include "station.h"
#include "porta_host.h"

namespace {

const char* TAG = "radio_identity";

// 10 ms ticks: how often the version is asked for again while unanswered, and how long UI;'s answer
// is waited for after VN;'s, which is sent with it and answered first.
constexpr int kAskEveryTicks = 200;
constexpr int kSettleTicks = 50;
// How long a linked radio whose settings are never read holds the link-up's dial set back.
constexpr int kGiveUpTicks = 500;

bool s_done;
int s_linked_ticks;

}  // namespace

void radio_identity_tick(bool busy)
{
    static int s_ticks;
    static int s_settle;
    radio_config_t config;
    s_linked_ticks = radio_control_ready() ? s_linked_ticks + 1 : 0;
    // An HL2 is named by the MAC it answers discovery with, each time that changes while it is the radio.
    static char s_hl2[13];
    if (porta_p4_station_radio() != kStationRadioHl2) {
        s_hl2[0] = 0;
    } else {
        char mac[13];
        if (!busy && hl2_transport_mac(mac, sizeof(mac)) && strcmp(mac, s_hl2) != 0) {
            snprintf(s_hl2, sizeof(s_hl2), "%s", mac);
            const bool changed = porta_p4_radio_identified(mac);
            ESP_LOGI(TAG, "radio is \"%s\" (the HL2's MAC address); settings %s", mac,
                     changed ? "switched to this radio's" : "already this radio's");
        }
    }
    // The radio's settings are read once a link-up and forgotten when it goes, so each radio
    // plugged in is asked afresh.
    if (porta_p4_station_radio() != kStationRadioQmx || !radio_control_get_config(&config)) {
        s_done = false;
        s_ticks = 0;
        s_settle = 0;
        return;
    }
    if (s_done || busy) {
        return;
    }
    char firmware[16];
    if (!radio_control_get_version(firmware, sizeof(firmware))) {
        if (s_ticks++ % kAskEveryTicks == 0) {
            (void)radio_control_query_version();
        }
        return;
    }
    char identity[40];
    const char* source = "its UI; answer";
    if (!radio_control_get_identity(identity, sizeof(identity))) {
        if (s_settle++ < kSettleTicks) {
            return;
        }
        // Neither: its model tells a QMX from a QMX+, though not two of one model apart.
        snprintf(identity, sizeof(identity), "%s", config.model);
        source = "its model: it gave no UI; answer";
    }
    s_done = true;
    const bool changed = porta_p4_radio_identified(identity);
    ESP_LOGI(TAG, "radio is \"%s\" (%s); settings %s", identity, source,
             changed ? "switched to this radio's" : "already this radio's");
}

bool radio_identity_settled()
{
    return s_done || porta_p4_station_radio() != kStationRadioQmx || s_linked_ticks > kGiveUpTicks;
}
