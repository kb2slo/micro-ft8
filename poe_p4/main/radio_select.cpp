// The chosen radio: what feeds channel 0 and what the station's controls act on (radio_select.h).
//
// Both transports stay installed once started: the USB host for the QMX, Ethernet for the HL2. Choosing a radio
// changes which one is active, so there is no teardown and no restart, and a QMX left plugged in is never reset by a
// change (a P4 reset can wedge its USB, docs/architecture/main_board.md, Host). When the QMX and the HL2 both become
// channels (docs/roadmap/hl2-support.md, Open), this file is what is replaced: no component knows which radio is active.

#include <atomic>

#include "esp_log.h"

#include "decode_tx_state.h"
#include "radio_control.h"
#include "station.h"

#include "hl2_radio.h"
#include "hl2_rx_frontend.h"
#include "hl2_transport.h"
#include "porta_host.h"
#include "qmx_iq_channel.h"
#include "qmx_transport.h"
#include "radio_select.h"
#include "rx_source.h"
#include "tx_scheduler.h"

static const char* TAG = "radio_select";

static std::atomic<bool> s_qmx_active{false};
static std::atomic<bool> s_hl2_active{false};
static bool s_qmx_started = false;

void radio_select_apply(int station_radio)
{
    // An armed transmission that has not keyed yet would key whichever backend is active when its slot comes.
    tx_scheduler_cancel();
    if (station_radio == kStationRadioHl2) {
        s_qmx_active = false;
        // Without transmit built in (hl2_radio.h) the HL2 has no backend: nothing can be
        // keyed or retuned, a QMX still on the Host port included.
        if (kHl2TransmitBuilt) {
            hl2_radio_start();
        }
        radio_control_set_backend(kHl2TransmitBuilt ? RADIO_CONTROL_HL2 : RADIO_CONTROL_NONE);
        hl2_transport_set_dial(static_cast<uint32_t>(porta_p4_station_freq_hz()));
        s_hl2_active = true;
        if (!hl2_transport_set_active(true)) {
            ESP_LOGE(TAG, "the HL2 is chosen but Ethernet did not start: no radio is active");
        }
        ESP_LOGI(TAG, "radio: HL2");
        return;
    }
    s_hl2_active = false;
    hl2_transport_set_active(false);
    radio_control_set_backend(RADIO_CONTROL_QMX);
    if (!s_qmx_started) {
        qmx_transport_start();
        s_qmx_started = true;
    } else {
        // CAT may already be open: let the main loop push the station's band to the VFO, as on a CAT open.
        decode_tx_state_set_cdc_initial_sync_pending(true);
    }
    s_qmx_active = true;
    ESP_LOGI(TAG, "radio: QMX");
}

bool radio_select_hl2_feeds_decode(void)
{
    return s_hl2_active;
}

// Each radio's receive source (rx_source.h). A pair window ends a refusal that crosses Port A in
// PORTA_EVENT_TEXT_MAX characters, so each is held to kRxPairWindowMax.
static const char kQmxPairWindow[] = "a QMX hears -33 to +6 kHz";
static const char kHl2PairWindow[] = "an HL2 hears up to 34 kHz";
static_assert(sizeof kQmxPairWindow - 1 <= kRxPairWindowMax, "the QMX's pair window is cut off in a refusal");
static_assert(sizeof kHl2PairWindow - 1 <= kRxPairWindowMax, "the HL2's pair window is cut off in a refusal");
static const rx_source_ops_t kQmxRxSource = {
    .name = "QMX",
    .pair_window = kQmxPairWindow,
    .place = qmx_rx_place,
    .ready = qmx_audio_ready,
    .set_placement = qmx_audio_set_placement,
    .read = qmx_audio_read_ft8_samples,
    .should_stop = qmx_audio_should_stop,
    .take_frontend_us = qmx_audio_take_frontend_us,
};

static const rx_source_ops_t kHl2RxSource = {
    .name = "HL2",
    .pair_window = kHl2PairWindow,
    .place = hl2_rx_place,
    .ready = hl2_audio_ready,
    .set_placement = hl2_audio_set_placement,
    .read = hl2_audio_read_ft8_samples,
    .should_stop = hl2_audio_should_stop,
    .take_frontend_us = hl2_audio_take_frontend_us,
};

const rx_source_ops_t* rx_source_for_radio(int station_radio)
{
    if (station_radio == kStationRadioHl2) {
        return &kHl2RxSource;
    }
    return station_radio == kStationRadioQmx ? &kQmxRxSource : nullptr;
}

const rx_source_ops_t* rx_source_active(void)
{
    if (s_hl2_active) {
        return &kHl2RxSource;
    }
    return s_qmx_active ? &kQmxRxSource : nullptr;
}

bool radio_select_audio_ready(void)
{
    const rx_source_ops_t* source = rx_source_active();
    return source && source->ready();
}
