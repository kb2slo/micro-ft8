#include "radio_identity.h"

#include <cstdio>

#include "esp_log.h"
#include "radio_control.h"
#include "station.h"
#include "porta_host.h"

namespace {

const char* TAG = "radio_identity";

// 10 ms ticks: how often the version is asked for again while unanswered, and how long UI;'s answer
// is waited for after VN;'s, which is sent with it and answered first.
constexpr int kAskEveryTicks = 200;
constexpr int kSettleTicks = 50;

}  // namespace

void radio_identity_tick(bool busy)
{
    static bool s_done;
    static int s_ticks;
    static int s_settle;
    radio_config_t config;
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
    const char* source = "its UI; answer or USB serial number";
    if (!radio_control_get_identity(identity, sizeof(identity))) {
        if (s_settle++ < kSettleTicks) {
            return;
        }
        // Neither: its model tells a QMX from a QMX+, though not two of one model apart.
        snprintf(identity, sizeof(identity), "%s", config.model);
        source = "its model: it gave no UI; answer and no USB serial number";
    }
    s_done = true;
    const bool changed = porta_p4_radio_identified(identity);
    ESP_LOGI(TAG, "radio is \"%s\" (%s); settings %s", identity, source,
             changed ? "switched to this radio's" : "already this radio's");
}
