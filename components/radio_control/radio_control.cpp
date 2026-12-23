#include <cstdio>
#include <cstring>

#include "dial_history.h"
#include "rtc_core.h"
#include "radio_control.h"

#include "radio_control_backend.h"
#include "tx_timing.h"

#include "esp_log.h"
#include "esp_timer.h"

#include <atomic>

static const char* TAG = "RADIO_CTRL";

static radio_control_backend_t s_backend = RADIO_CONTROL_QMX;
// The TX scheduler keys and ends a transmission from one task; the Port A tick reads this from another.
static std::atomic<int> s_tx_retuned_hz{0};
// radio_control_hold_tx(): set and cleared from the Port A task, read by whichever task would key.
static std::atomic<bool> s_tx_held{false};
// radio_control_keyed(): written where the radio is keyed and un-keyed, read by the main loop's watchdog.
static std::atomic<int> s_keyed{RADIO_KEYED_NONE};
static std::atomic<int64_t> s_keyed_since_ms{0};

static void note_keyed(radio_keyed_t key) {
    if (key == RADIO_KEYED_NONE) {
        s_keyed.store(RADIO_KEYED_NONE);
        return;
    }
    // A Tune pressed again, or a begin after a begin, keeps the first key's time: the carrier never stopped.
    if (s_keyed.load() != key) {
        s_keyed_since_ms.store(esp_timer_get_time() / 1000);
        s_keyed.store(key);
    }
}

static const radio_control_capabilities_t k_capabilities_none = {};

static const radio_control_ops_t* s_hl2_ops = nullptr;

void radio_control_set_hl2_ops(const radio_control_ops_t* ops) {
    s_hl2_ops = ops;
}

static const radio_control_ops_t* current_ops(void) {
    switch (s_backend) {
    case RADIO_CONTROL_QMX:
        return radio_control_qmx_get_ops();
    case RADIO_CONTROL_NONE:
        return nullptr;
    case RADIO_CONTROL_HL2:
        return s_hl2_ops;
    }
    return radio_control_qmx_get_ops();
}

void radio_control_set_backend(radio_control_backend_t backend) {
    s_backend = backend;
    const radio_control_ops_t* ops = current_ops();
    ESP_LOGI(TAG, "Selected radio control backend=%s", ops ? ops->name : "none");
}

radio_control_backend_t radio_control_get_backend(void) {
    return s_backend;
}

const char* radio_control_backend_name(radio_control_backend_t backend) {
    switch (backend) {
    case RADIO_CONTROL_QMX:
        return "qmx";
    case RADIO_CONTROL_NONE:
        return "none";
    case RADIO_CONTROL_HL2:
        return "hl2";
    }
    return "unknown";
}

const radio_control_capabilities_t* radio_control_get_capabilities(void) {
    const radio_control_ops_t* ops = current_ops();
    if (!ops || !ops->capabilities) {
        return &k_capabilities_none;
    }
    return ops->capabilities;
}

bool radio_control_ready(void) {
    const radio_control_ops_t* ops = current_ops();
    if (!ops || !ops->ready) return false;
    return ops->ready();
}

esp_err_t radio_control_on_audio_start(void) {
    const radio_control_ops_t* ops = current_ops();
    if (!ops || !ops->on_audio_start) return ESP_ERR_INVALID_STATE;
    return ops->on_audio_start();
}

esp_err_t radio_control_sync_frequency_mode(int freq_hz) {
    const radio_control_ops_t* ops = current_ops();
    if (!ops || !ops->sync_frequency_mode) return ESP_ERR_INVALID_STATE;
    const esp_err_t err = ops->sync_frequency_mode(freq_hz);
    // A radio that reports its frequency is believed instead (radio_control_dial_tick()): it can refuse a
    // frequency it has no band for and stay where it was. One that cannot report is where we set it.
    if (err == ESP_OK && freq_hz > 0 && !ops->get_state) dial_history_note(rtc_now_ms(), (uint32_t)freq_hz);
    return err;
}

void radio_control_dial_tick(void) {
    static uint32_t s_seen = 0;
    const uint32_t changes = radio_control_state_changes();
    if (changes == s_seen) return;
    // Not consumed while the radio transmits or is retuned for a transmission: that dial is ours, and the
    // report after it, back on the receive dial, is the one to note.
    if (radio_control_tx_retuned_hz() != 0) return;
    radio_state_t rs;
    if (!radio_control_get_state(&rs) || rs.transmitting) return;
    s_seen = changes;
    if (rs.freq_hz > 0) dial_history_note(rtc_now_ms(), (uint32_t)rs.freq_hz);
}

void radio_control_hold_tx(bool on) {
    if (s_tx_held.exchange(on) == on) return;
    if (on) {
        ESP_LOGW(TAG, "Transmit held off");
    } else {
        ESP_LOGW(TAG, "Transmit allowed again");
    }
}

bool radio_control_tx_held(void) {
    return s_tx_held.load();
}

esp_err_t radio_control_begin_tx(int tx_dial_hz, int tx_base_hz, int rx_dial_hz) {
    if (s_tx_held.load()) return ESP_ERR_INVALID_STATE;
    radio_control_reset_tx_power_swr();
    const radio_control_ops_t* ops = current_ops();
    if (!ops || !ops->begin_tx) return ESP_ERR_INVALID_STATE;
    // Set before the radio is told, so a failed begin is still undone by the end_tx() its caller sends.
    s_tx_retuned_hz.store(tx_dial_hz != rx_dial_hz ? tx_dial_hz : 0);
    note_keyed(RADIO_KEYED_MESSAGE);
    return ops->begin_tx(tx_dial_hz, tx_base_hz, rx_dial_hz);
}

esp_err_t radio_control_set_tone_hz(float tone_hz) {
    const radio_control_ops_t* ops = current_ops();
    if (!ops || !ops->set_tone_hz) return ESP_ERR_INVALID_STATE;
    return ops->set_tone_hz(tone_hz);
}

esp_err_t radio_control_end_tx(void) {
    // Asked to stop: no longer ours to time, whatever the radio answers (a backend with no end_tx included).
    note_keyed(RADIO_KEYED_NONE);
    const radio_control_ops_t* ops = current_ops();
    if (!ops || !ops->end_tx) return ESP_ERR_INVALID_STATE;
    const esp_err_t err = ops->end_tx();
    s_tx_retuned_hz.store(0);
    return err;
}

int radio_control_tx_retuned_hz(void) {
    return s_tx_retuned_hz.load();
}

esp_err_t radio_control_key_up(void) {
    const radio_control_ops_t* ops = current_ops();
    if (!ops || !ops->key_up) return ESP_ERR_NOT_SUPPORTED;
    return ops->key_up();
}

int radio_control_tone_lead_ms(void) {
    return current_ops() ? kTxToneLeadMs : 0;
}

static esp_err_t set_carrier(bool enable, int tx_dial_hz, int tone_hz, int rx_dial_hz, bool prime) {
    if (!enable) note_keyed(RADIO_KEYED_NONE);
    const radio_control_ops_t* ops = current_ops();
    if (!ops || !ops->set_tune) return ESP_ERR_INVALID_STATE;
    if (enable && s_tx_held.load()) return ESP_ERR_INVALID_STATE;
    if (enable) {
        s_tx_retuned_hz.store(tx_dial_hz != rx_dial_hz ? tx_dial_hz : 0);  // before the radio is told, as a message's
        note_keyed(RADIO_KEYED_TUNE);
    }
    const esp_err_t err = ops->set_tune(enable, tx_dial_hz, tone_hz, rx_dial_hz, prime);
    if (!enable) s_tx_retuned_hz.store(0);
    // Not yet on the band asked for: nothing was keyed (radio_control_backend.h), so nothing for the watchdog.
    if (enable && err == ESP_ERR_NOT_FINISHED) {
        s_tx_retuned_hz.store(0);
        note_keyed(RADIO_KEYED_NONE);
    }
    return err;
}

esp_err_t radio_control_set_tune(bool enable, int tx_dial_hz, int tone_hz, int rx_dial_hz) {
    return set_carrier(enable, tx_dial_hz, tone_hz, rx_dial_hz, false);
}

esp_err_t radio_control_set_prime(bool enable, int tx_dial_hz, int tone_hz, int rx_dial_hz) {
    return set_carrier(enable, tx_dial_hz, tone_hz, rx_dial_hz, true);
}

bool radio_control_has_tune(void) {
    const radio_control_ops_t* ops = current_ops();
    return ops && ops->set_tune;
}

radio_keyed_t radio_control_keyed(int64_t* since_ms) {
    const radio_keyed_t key = (radio_keyed_t)s_keyed.load();
    if (since_ms && key != RADIO_KEYED_NONE) *since_ms = s_keyed_since_ms.load();
    return key;
}

esp_err_t radio_control_set_time(int hour, int minute, int second) {
    const radio_control_ops_t* ops = current_ops();
    if (!ops || !ops->set_time) return ESP_ERR_NOT_SUPPORTED;
    return ops->set_time(hour, minute, second);
}

esp_err_t radio_control_begin_cpfsk_tx(float base_hz,
                                       const uint8_t* symbols,
                                       size_t symbol_count,
                                       float tone_spacing_hz,
                                       uint32_t samples_per_symbol,
                                       float gaussian_bt,
                                       int start_in_ms,
                                       int key_to_rf_ms) {
    const radio_control_ops_t* ops = current_ops();
    if (!ops || !ops->begin_cpfsk_tx) return ESP_ERR_NOT_SUPPORTED;
    if (s_tx_held.load()) return ESP_ERR_INVALID_STATE;
    return ops->begin_cpfsk_tx(base_hz, symbols, symbol_count, tone_spacing_hz,
                               samples_per_symbol, gaussian_bt, start_in_ms, key_to_rf_ms);
}

bool radio_control_tx_status(radio_tx_status_t* out) {
    const radio_control_ops_t* ops = current_ops();
    if (!ops || !ops->tx_status) return false;
    return ops->tx_status(out);
}

bool radio_control_tx_settled(void) {
    const radio_control_ops_t* ops = current_ops();
    return !ops || !ops->tx_settled || ops->tx_settled();
}

void radio_control_clear_tx_latch(void) {
    const radio_control_ops_t* ops = current_ops();
    if (ops && ops->clear_tx_latch) ops->clear_tx_latch();
}

// The sweep keys through the backend's table directly, and keeps its pointer for a whole run, so the hold is
// checked in the key it is handed, not where the table is asked for.
static esp_err_t swr_key_unless_held(void) {
    if (s_tx_held.load()) return ESP_ERR_INVALID_STATE;
    const radio_control_ops_t* ops = current_ops();
    return ops && ops->swr_io && ops->swr_io->key ? ops->swr_io->key() : ESP_ERR_INVALID_STATE;
}

const radio_swr_io_t* radio_control_swr_io(void) {
    if (!radio_control_get_capabilities()->can_swr_sweep) {
        return nullptr;
    }
    const radio_control_ops_t* ops = current_ops();
    if (!ops || !ops->swr_io) return nullptr;
    // The backend's table with our key in place of its own. One copy serves: it is made again when another backend's table is asked for.
    static radio_swr_io_t s_io;
    static std::atomic<const radio_swr_io_t*> s_io_of{nullptr};
    if (s_io_of.load() != ops->swr_io) {
        s_io = *ops->swr_io;
        if (s_io.key) s_io.key = swr_key_unless_held;
        s_io_of.store(ops->swr_io);
    }
    return &s_io;
}

const radio_swr_lock_t* radio_control_swr_lock(void) {
    if (!radio_control_get_capabilities()->can_sr) {
        return nullptr;
    }
    const radio_control_ops_t* ops = current_ops();
    return ops ? ops->swr_lock : nullptr;
}

esp_err_t radio_control_power_off(void) {
    const radio_control_ops_t* ops = current_ops();
    if (!ops || !radio_control_get_capabilities()->can_ps0 || !ops->power_off) return ESP_ERR_NOT_SUPPORTED;
    return ops->power_off();
}

esp_err_t radio_control_query_state(void) {
    const radio_control_ops_t* ops = current_ops();
    if (!ops || !ops->query_state) return ESP_ERR_NOT_SUPPORTED;
    return ops->query_state();
}

esp_err_t radio_control_query_version(void) {
    const radio_control_ops_t* ops = current_ops();
    if (!ops || !ops->query_version) return ESP_ERR_NOT_SUPPORTED;
    return ops->query_version();
}

bool radio_control_get_version(char* out, size_t cap) {
    const radio_control_ops_t* ops = current_ops();
    return ops && ops->get_version && ops->get_version(out, cap);
}

bool radio_control_get_identity(char* out, size_t cap) {
    const radio_control_ops_t* ops = current_ops();
    return ops && ops->get_identity && ops->get_identity(out, cap);
}

bool radio_control_get_config(radio_config_t* out) {
    const radio_control_ops_t* ops = current_ops();
    return ops && ops->get_config && ops->get_config(out);
}

const char* radio_control_set_ptt_outputs(radio_ptt_keying_t keying) {
    const radio_control_ops_t* ops = current_ops();
    if (!ops || !ops->set_ptt_outputs) return "this radio cannot set its PTT outputs";
    return ops->set_ptt_outputs(keying);
}

const char* radio_control_set_setting(radio_setting_t setting, const char* value) {
    const radio_control_ops_t* ops = current_ops();
    if (!ops || !ops->set_setting) return "this radio cannot set its settings";
    if (!radio_setting_key(setting)) return "unknown setting";
    return ops->set_setting(setting, value);
}

void radio_control_reread_config(void) {
    const radio_control_ops_t* ops = current_ops();
    if (ops && ops->reread_config) ops->reread_config();
}

bool radio_control_config_write_status(radio_write_kind_t kind, char* out, size_t cap) {
    const radio_control_ops_t* ops = current_ops();
    return ops && ops->config_write_status && ops->config_write_status(kind, out, cap);
}

static const char* const kRadioSettingKey[RADIO_SETTING_COUNT] = {"radio_tune_pct", "radio_pa_volts", "radio_rx_outside_band"};

const char* radio_setting_key(radio_setting_t setting) {
    return setting >= 0 && setting < RADIO_SETTING_COUNT ? kRadioSettingKey[setting] : nullptr;
}

radio_setting_t radio_setting_from_key(const char* key) {
    for (int i = 0; key && i < RADIO_SETTING_COUNT; ++i) {
        if (strcmp(key, kRadioSettingKey[i]) == 0) return static_cast<radio_setting_t>(i);
    }
    return RADIO_SETTING_COUNT;
}

static char flag_char(int8_t flag) {
    return flag == 1 ? '1' : flag == 0 ? '0' : '?';
}

size_t radio_config_format(const radio_config_t* config, char* out, size_t cap) {
    if (!out || cap == 0) {
        return 0;
    }
    out[0] = 0;
    if (!config) {
        return 0;
    }
    size_t len = 0;
    auto put = [&](const char* fmt, auto... args) {
        if (len < cap) {
            const int n = snprintf(out + len, cap - len, fmt, args...);
            len = n < 0 ? len : (len + (size_t)n < cap ? len + (size_t)n : cap - 1);
        }
    };
    const int count = config->band_count < RADIO_CONFIG_BANDS_MAX ? config->band_count : RADIO_CONFIG_BANDS_MAX;
    put("radio_model=%s\nradio_bands=", config->model);
    for (int i = 0; i < count; ++i) {
        put(i ? " %d" : "%d", config->bands[i].band_m);
    }
    put("\nradio_band_tx=");
    for (int i = 0; i < count; ++i) {
        put(i ? " %c" : "%c", flag_char(config->bands[i].transmit));
    }
    put("\nradio_ptt=");
    for (int i = 0; i < count; ++i) {
        const radio_band_config_t& b = config->bands[i];
        put(i ? " %c%c%c%c" : "%c%c%c%c", flag_char(b.tx_ptt_5v), flag_char(b.tx_ptt_ground), flag_char(b.rx_ptt_5v),
            flag_char(b.rx_ptt_ground));
    }
    put("\nradio_ptt_serial=%c\nradio_band_hz=", flag_char(config->ptt_is_serial));
    for (int i = 0; i < count; ++i) {
        const radio_band_config_t& b = config->bands[i];
        if (b.min_hz && b.max_hz) {
            put(i ? " %lu-%lu" : "%lu-%lu", (unsigned long)b.min_hz, (unsigned long)b.max_hz);
        } else {
            put(i ? " ?" : "?");
        }
    }
    put("\nradio_rx_outside=%c\n", flag_char(config->rx_outside_bands));
    for (int i = 0; i < RADIO_SETTING_COUNT; ++i) {
        if (config->settings[i][0]) {
            put("%s=%s\n", kRadioSettingKey[i], config->settings[i]);
        }
    }
    return len;
}

bool radio_config_hears(const radio_config_t* config, uint32_t dial_hz, bool in_ham_band) {
    if (!config) {
        return true;
    }
    const int count = config->band_count < RADIO_CONFIG_BANDS_MAX ? config->band_count : RADIO_CONFIG_BANDS_MAX;
    bool any_range = false, in_range = false;
    for (int i = 0; i < count; ++i) {
        const radio_band_config_t& b = config->bands[i];
        if (b.min_hz && b.max_hz) {
            any_range = true;
            in_range = in_range || (dial_hz >= b.min_hz && dial_hz <= b.max_hz);
        }
    }
    if (any_range && !in_range) {
        return false;
    }
    return config->rx_outside_bands != 0 || in_ham_band;
}

radio_rx_path_event_t radio_control_rx_path_tick(bool busy) {
    const radio_control_ops_t* ops = current_ops();
    if (!ops || !ops->rx_path_tick) return RADIO_RX_PATH_NONE;
    return ops->rx_path_tick(busy);
}

esp_err_t radio_control_set_push(bool on) {
    const radio_control_ops_t* ops = current_ops();
    if (!ops || !ops->set_push) return ESP_ERR_NOT_SUPPORTED;
    return ops->set_push(on);
}

uint32_t radio_control_state_changes(void) {
    const radio_control_ops_t* ops = current_ops();
    return ops && ops->state_changes ? ops->state_changes() : 0;
}

bool radio_control_get_state(radio_state_t* out) {
    const radio_control_ops_t* ops = current_ops();
    return ops && ops->get_state && ops->get_state(out);
}

void radio_control_reset_tx_power_swr(void) {
    const radio_control_ops_t* ops = current_ops();
    if (!ops || !ops->reset_tx_power_swr) return;
    ops->reset_tx_power_swr();
}

static bool power_swr_supported(void) {
    const radio_control_capabilities_t* capabilities = radio_control_get_capabilities();
    return capabilities->has_wattmeter || capabilities->has_swr;
}

void radio_control_poll_tx_power_swr(void) {
    if (!power_swr_supported()) {
        return;
    }
    const radio_control_ops_t* ops = current_ops();
    if (!ops || !ops->poll_tx_power_swr) return;
    ops->poll_tx_power_swr();
}

bool radio_control_get_tx_power_swr(float* power_w, float* swr) {
    if (!power_swr_supported()) {
        return false;
    }
    const radio_control_ops_t* ops = current_ops();
    if (!ops || !ops->get_tx_power_swr) return false;
    return ops->get_tx_power_swr(power_w, swr);
}
