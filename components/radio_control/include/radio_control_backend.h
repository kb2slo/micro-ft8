#pragma once

#include <stddef.h>
#include <stdint.h>

#include "radio_control.h"

typedef struct {
    const char* name;
    const radio_control_capabilities_t* capabilities;
    bool (*ready)(void);
    esp_err_t (*on_audio_start)(void);
    esp_err_t (*sync_frequency_mode)(int freq_hz);
    // tx_dial_hz differs from rx_dial_hz when the transmission retunes (tx_timing.h, tx_plan()): the radio moves
    // there before keying and back to rx_dial_hz in end_tx(). Equal, nothing is retuned.
    esp_err_t (*begin_tx)(int tx_dial_hz, int tx_base_hz, int rx_dial_hz);
    esp_err_t (*set_tone_hz)(float tone_hz);
    esp_err_t (*end_tx)(void);
    esp_err_t (*key_up)(void);         // stop RF but stay keyed; null = RX; is the only way
    // A steady carrier until taken off: Tune, and the amplifier prime (`prime`: at the radio's least level that
    // a sensing amplifier reads, where it has a level); null = no Tune. ESP_ERR_NOT_FINISHED from enable says
    // nothing was keyed because the radio is still taking a band change, and to ask again.
    // tx_dial_hz differs from rx_dial_hz when the carrier is not on the receive dial: the radio is back on rx_dial_hz
    // after it, however it ends (a set_tune(false) or an end_tx()).
    esp_err_t (*set_tune)(bool enable, int tx_dial_hz, int tone_hz, int rx_dial_hz, bool prime);
    esp_err_t (*set_time)(int hour, int minute, int second);
    void (*reset_tx_power_swr)(void);
    void (*poll_tx_power_swr)(void);
    bool (*get_tx_power_swr)(float* power_w, float* swr);
    // Null for a radio that takes its tones over CAT (QMX). The first symbol starts on the air start_in_ms
    // from the call, the radio keyed key_to_rf_ms before it (radio_control.h).
    esp_err_t (*begin_cpfsk_tx)(float base_hz,
                                const uint8_t* symbols,
                                size_t symbol_count,
                                float tone_spacing_hz,
                                uint32_t samples_per_symbol,
                                float gaussian_bt,
                                int start_in_ms,
                                int key_to_rf_ms);
    bool (*tx_status)(radio_tx_status_t* out);  // null = the radio cannot end a transmission by itself
    // Whether a transmission may be handed over now: what the last one moved is back (an HL2's low-pass, held
    // and put back after each transmission on another band's). Null = always.
    bool (*tx_settled)(void);
    void (*clear_tx_latch)(void);               // null = it has no latch
    const radio_swr_io_t* swr_io;  // null = cannot sweep
    const radio_swr_lock_t* swr_lock;  // null = no SWR-protection lock to read
    esp_err_t (*power_off)(void);      // null = cannot be switched off over CAT (QMX PS0;; can_ps0)
    esp_err_t (*query_state)(void);    // null = the radio cannot report its state
    bool (*get_state)(radio_state_t* out);
    esp_err_t (*query_version)(void);  // null = the radio cannot report its firmware
    bool (*get_version)(char* out, size_t cap);
    bool (*get_identity)(char* out, size_t cap);  // null = nothing tells two of this radio apart
    radio_rx_path_event_t (*rx_path_tick)(bool busy);  // null = one receive output only
    esp_err_t (*set_push)(bool on);    // null = the radio cannot push its state (QMX AI2; / AI0;)
    uint32_t (*state_changes)(void);   // null = no pushes; counts changes of the radio's reported state
    bool (*get_config)(radio_config_t* out);  // null = the radio cannot report its configuration
    const char* (*set_ptt_outputs)(radio_ptt_keying_t keying);  // null = cannot set them
    const char* (*set_setting)(radio_setting_t setting, const char* value);  // null = cannot set any
    bool (*config_write_status)(radio_write_kind_t kind, char* out, size_t cap);
    void (*reread_config)(void);  // null = nothing to read
} radio_control_ops_t;

const radio_control_ops_t* radio_control_qmx_get_ops(void);

// The HL2's table: board code, since it drives the Ethernet stream (poe_p4/main/hl2_radio.cpp). Registered once,
// at start, before RADIO_CONTROL_HL2 is selected; the pointer must stay valid.
void radio_control_set_hl2_ops(const radio_control_ops_t* ops);
