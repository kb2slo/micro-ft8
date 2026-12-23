#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    RADIO_CONTROL_QMX = 0,
    // No radio under our control: every operation is unsupported and ready() is false. An HL2 whose transmit is
    // not built in (docs/architecture/hl2.md, Safety), and any radio that must not be keyed.
    RADIO_CONTROL_NONE = 1,
    // The HL2, transmitting: the table the board registers with radio_control_set_hl2_ops()
    // (radio_control_backend.h). With none registered it is RADIO_CONTROL_NONE.
    RADIO_CONTROL_HL2 = 2,
} radio_control_backend_t;

typedef struct {
    bool has_wattmeter;
    bool has_swr;
    bool can_set_time;
    bool audio_is_uac;
    bool can_swr_sweep;
    bool can_ps0;
    bool can_sr;  // SR; reads the SWR-protection lock (QMX 1_04_004 and later; the firmware may still refuse it)
    // What the radio needs of a transmission's start, beside the operator's minimum TX delay (tx_timing.h,
    // tx_start_to_rf_ms()). Both 0 for a radio keyed tone by tone, the moment TX; returns (a QMX).
    int key_to_rf_ms;  // the least it is keyed ahead of its first RF: its own relay and bias (an HL2: 60 ms)
    int handover_ms;   // from being handed the whole waveform (radio_control_begin_cpfsk_tx()) to keying; over 0
                       // only for a radio that takes one (an HL2), which is how the scheduler knows it is one
} radio_control_capabilities_t;

// What an SWR sweep needs from the radio, one operation per call, none of them
// blocking on a reply (swr_sweep.h owns the timing). Replies come back through
// frequency_reply()/swr_reply(), which hold a value only after the matching query and
// only until clear_replies(). The comments are a QMX's CAT (docs/architecture/radio.md, QMX SWR Tune over CAT);
// an HL2 has nothing to ask, keys a carrier through its transmit session and answers from it
// (poe_p4/main/hl2_radio.cpp; docs/architecture/hl2.md, Transmit).
typedef struct {
    esp_err_t (*unkey)(void);            // RX;
    esp_err_t (*mode_digital)(void);     // MD6;
    esp_err_t (*set_frequency)(int hz);  // FA<hz>;
    esp_err_t (*query_frequency)(void);  // FA;
    esp_err_t (*key)(void);              // MD8; enters SWR Tune, which keys by itself
    esp_err_t (*query_swr)(void);        // SW;
    bool (*frequency_reply)(int* hz);
    bool (*swr_reply)(int* hundredths);
    void (*clear_replies)(void);
    esp_err_t (*restore)(int hz);        // MD6, FR0, FT0, FA: the operating dial again
    // Why no sweep can start now, for the page (under 48 characters), or NULL when one can. May itself be NULL:
    // a radio with nothing to refuse (a QMX). Asked once, before a sweep starts.
    const char* (*refusal)(void);
    // The radio moves under its carrier (an HL2): between the points of a range the sweep neither unkeys nor sets
    // the mode, set_frequency() moves the keyed carrier, and swr_reply() answers only once it has a reading of
    // the new frequency, so nothing is waited out or discarded after a move. False for a QMX, which refuses FA
    // while keyed.
    bool holds_key;
} radio_swr_io_t;

// The radio's SWR-protection lock, one CAT command per call and none blocking on a reply
// (the caller owns the timing). The reply holds a value only after the matching query and
// only until the next reset of the radio's replies (a TX begin or end, a disconnect).
// QMX only; see docs/architecture/radio.md (SWR protection trips on a QMX).
typedef struct {
    esp_err_t (*query)(void);             // SR;
    bool (*reply)(bool* locked);          // the last SR reply
    esp_err_t (*clear)(void);             // SR0;, then SR; so the reply reads it back
    void (*poll_with_meters)(bool on);    // PC;SW;SR; instead of PC;SW; in the TX poll
} radio_swr_lock_t;

// What the radio says of itself (IF;): where it is, not where we put it. The reply holds a value
// only after the matching query and only until the next reset of the radio's replies.
typedef struct {
    int freq_hz;
    bool transmitting;
    int mode;   // the MD digit
    bool split;
} radio_state_t;

// The radio's own configuration, as it reports it (QMX: the Menu Manager read at link-up,
// architecture/radio.md, The QMX's settings, read at link-up). Flags: 1 on, 0 off, -1 not read.
#define RADIO_CONFIG_BANDS_MAX 16
typedef struct {
    int band_m;  // 160, 80, ... 6
    int8_t transmit;
    int8_t tx_ptt_5v;
    int8_t tx_ptt_ground;
    int8_t rx_ptt_5v;
    int8_t rx_ptt_ground;
    uint32_t min_hz;  // a dial from min_hz to max_hz is this band's, through its filters; 0 each: not read
    uint32_t max_hz;
} radio_band_config_t;

// The radio's own settings that Settings > Radio & bands shows and writes (architecture/radio.md,
// The radio's settings in Radio & bands). Held by the radio and never stored by us: read at each
// link-up, written only when the operator changes one. Each has its config-reply key.
typedef enum {
    RADIO_SETTING_TUNE_PCT = 0,  // radio_tune_pct: the SWR Tune carrier's power, % (QMX Protection > Tune %)
    RADIO_SETTING_PA_VOLTS,      // radio_pa_volts: the PA's supply ceiling, V, which sets the output power
                                 // (QMX Protection > Max. PA voltage)
    RADIO_SETTING_RX_OUTSIDE,    // radio_rx_outside_band: ON or OFF, whether the dial may leave the amateur
                                 // bands (QMX System config > RX outside band)
    RADIO_SETTING_COUNT,
} radio_setting_t;
#define RADIO_SETTING_VALUE_MAX 12  // a value's text, terminated
const char* radio_setting_key(radio_setting_t setting);  // "radio_tune_pct"; null out of range
// The setting a key names, or RADIO_SETTING_COUNT for none.
radio_setting_t radio_setting_from_key(const char* key);

typedef struct {
    char model[24];  // the radio's band set, such as "QMX+ 160-6m"; empty when not read
    int band_count;
    radio_band_config_t bands[RADIO_CONFIG_BANDS_MAX];
    int8_t ptt_is_serial;  // 1 the PTT jack is a serial port instead (QMX Serial 6 on PTT)
    // 1 the radio tunes anywhere inside a band's range, 0 only inside the amateur bands (QMX: RX outside band
    // ON, or Band limits None, against both otherwise), -1 not read.
    int8_t rx_outside_bands;
    char settings[RADIO_SETTING_COUNT][RADIO_SETTING_VALUE_MAX];  // as the radio gives each; empty: not read
} radio_config_t;

// What a radio_control_rx_path_tick() did.
typedef enum {
    RADIO_RX_PATH_NONE = 0,
    RADIO_RX_PATH_MATCHED,   // the radio reads back IQ mode
    RADIO_RX_PATH_MISMATCH,  // the radio reads back audio mode: nothing will decode
    RADIO_RX_PATH_NO_REPLY,  // the radio did not answer: a firmware without IQ mode
} radio_rx_path_event_t;

void radio_control_set_backend(radio_control_backend_t backend);
radio_control_backend_t radio_control_get_backend(void);
const char* radio_control_backend_name(radio_control_backend_t backend);
const radio_control_capabilities_t* radio_control_get_capabilities(void);

bool radio_control_ready(void);

// Asks the radio for its state (QMX IF;); ESP_ERR_NOT_SUPPORTED where it cannot say. Not a poll:
// the caller asks when the operator looks and after a sync, never during a slot.
esp_err_t radio_control_query_state(void);
// Asks the radio which firmware it runs (QMX VN;); ESP_ERR_NOT_SUPPORTED where it cannot say.
esp_err_t radio_control_query_version(void);
// The radio's firmware version, such as "1_04_004", once it has answered; false before that.
bool radio_control_get_version(char* out, size_t cap);
// What tells this radio from another of its kind, asked with the version (a QMX's UI;
// answer); false when it has given none. The station's settings are kept by it
// (docs/architecture/main_board.md, The settings file).
bool radio_control_get_identity(char* out, size_t cap);
// The last IF reply; false when none has arrived since the radio's replies were last reset.
bool radio_control_get_state(radio_state_t* out);
// The radio's configuration once it has been read since this radio connected; false before that,
// after a read that went unanswered, and for a radio that cannot report it.
bool radio_control_get_config(radio_config_t* out);
// Sets the radio's PTT outputs for an amplifier keyed from its PTT jack (QMX: the Menu Manager write,
// architecture/radio.md, Setting the PTT outputs): on every band whose Transmit is on, `keying`'s TX
// output alone, and the jack not a serial port; then the radio is read again. Starts the write and
// returns nullptr, or says why not. Its progress is radio_control_config_write_status().
typedef enum { RADIO_PTT_GROUND = 1, RADIO_PTT_5V = 2 } radio_ptt_keying_t;
const char* radio_control_set_ptt_outputs(radio_ptt_keying_t keying);
// Sets one of the radio's settings to `value` (a number, as the radio writes it), as its menu would
// (QMX: the Menu Manager write, architecture/radio.md, The radio's settings in Radio & bands); then
// the radio is read again. Starts the write and returns nullptr, or says why not.
const char* radio_control_set_setting(radio_setting_t setting, const char* value);
// What a write sets: the PTT outputs, or one setting. Each keeps its own status.
typedef enum { RADIO_WRITE_PTT = 0, RADIO_WRITE_SETTING = 1 } radio_write_kind_t;
// The last write of that kind for the config reply ("writing", "done 12", "nothing to write",
// "failed at <path>: ..."); false when none has run since this radio connected.
bool radio_control_config_write_status(radio_write_kind_t kind, char* out, size_t cap);
// Reads the radio's configuration again, as at link-up: for when the radio has shown that what was read no
// longer holds, a setting changed on its own menu since. radio_control_get_config() is false until it is read.
void radio_control_reread_config(void);
// `config` as the config reply's lines (architecture/webapp.md, Settings > Amplifier): radio_model,
// radio_bands (metres, space-separated, as active_bands), radio_band_tx (1, 0 or ? a band),
// radio_ptt (four characters a band: TX PTT +5V, TX PTT grounded, RX PTT +5V, RX PTT grounded, each
// 1, 0 or ?), radio_ptt_serial, radio_band_hz (each band's range, `min-max` in Hz, or ?), radio_rx_outside (1, 0 or ?), and each setting read (radio_tune_pct, ...). Writes at most `cap` bytes, always terminated; returns the length.
size_t radio_config_format(const radio_config_t* config, char* out, size_t cap);

// Whether a radio with this configuration tunes to `dial_hz` (architecture/radio.md, What a QMX tunes to): inside
// one of its bands' ranges, and, where the radio keeps to the amateur bands, inside one (`in_ham_band`, the
// caller's: station_band_of_khz()). What was not read is not held against the dial: a radio that then stays
// where it was is caught by its own report of where it is.
// Inline, so the simulator applies the same rule without the radio's backends (host_mock/sim_station.cpp).
static inline bool radio_config_hears(const radio_config_t* config, uint32_t dial_hz, bool in_ham_band) {
    if (!config) {
        return true;
    }
    const int count = config->band_count < RADIO_CONFIG_BANDS_MAX ? config->band_count : RADIO_CONFIG_BANDS_MAX;
    bool any_range = false, in_range = false;
    for (int i = 0; i < count; ++i) {
        const radio_band_config_t* b = &config->bands[i];
        if (b->min_hz && b->max_hz) {
            any_range = true;
            in_range = in_range || (dial_hz >= b->min_hz && dial_hz <= b->max_hz);
        }
    }
    if (any_range && !in_range) {
        return false;
    }
    return config->rx_outside_bands != 0 || in_ham_band;
}
// Asks the radio to push its state when it changes (QMX AI2;), or to stop (AI0;);
// ESP_ERR_NOT_SUPPORTED where it cannot. A radio without the command ignores it.
esp_err_t radio_control_set_push(bool on);
// How many times the radio's reported state has changed since boot, 0 where it cannot push.
// Compare with the count last seen, then read radio_control_get_state().
uint32_t radio_control_state_changes(void);

// Once per CAT link-up, sets the radio's receive output to I/Q (QMX `Q9 1;`) and reads it back; call
// it every main-loop pass. `busy`: a transmission, Tune, sweep or prime is running, so nothing is sent.
// RADIO_RX_PATH_NONE where the radio has no such choice. docs/architecture/radio.md, The QMX's
// receive output.
radio_rx_path_event_t radio_control_rx_path_tick(bool busy);

esp_err_t radio_control_on_audio_start(void);
// Tunes the radio. For a radio that cannot report its frequency, the dial's history (dial_history.h) notes freq_hz.
esp_err_t radio_control_sync_frequency_mode(int freq_hz);
// Call every main-loop pass: notes in the dial's history (dial_history.h), which labels decodes and the band a
// QSO is logged on, the frequency the radio last reported (QMX IF;, pushed with AI2; and asked after a sync). The
// radio's word, not what we asked for: it may have refused a tune, or the operator turned the knob. Not while it
// transmits or is retuned for a transmission.
void radio_control_dial_tick(void);
// tx_dial_hz other than rx_dial_hz retunes the radio for this transmission and back in radio_control_end_tx()
// (tx_timing.h, tx_plan()). Not a sync: the dial's history (dial_history.h) keeps rx_dial_hz.
esp_err_t radio_control_begin_tx(int tx_dial_hz, int tx_base_hz, int rx_dial_hz);
esp_err_t radio_control_set_tone_hz(float tone_hz);
esp_err_t radio_control_end_tx(void);
// The dial a transmission or a carrier retuned the radio to, from its key until it is ended; 0 when
// it is on its receive dial. What the radio reports meanwhile is ours, not the operator's.
int radio_control_tx_retuned_hz(void);
// RF off with PTT still held (QMX TA0;); ESP_ERR_NOT_SUPPORTED where end_tx() is the only stop.
esp_err_t radio_control_key_up(void);
// How long after the slot boundary a radio's first tone is due (tx_timing.h): WSJT-X's 0.5 s, whichever radio
// is selected; 0 with none.
int radio_control_tone_lead_ms(void);
// A steady carrier at tx_dial_hz + tone_hz until it is taken off, the radio then back on rx_dial_hz where that is
// another dial (as a transmission's, radio_control_begin_tx()): Tune, and the amplifier prime's pulse
// (amp_band_prime.h). Every radio's, by whatever it has: a QMX's SWR Tune mode (MD8;, at its own Tune power, the
// tone ignored), an HL2's own waveform under everything that guards a message (docs/architecture/hl2.md, Tune).
// ESP_ERR_INVALID_STATE with no radio or one that has no carrier (radio_control_has_tune()); any other error is
// the radio's refusal, and radio_control_tx_status() may say why.
esp_err_t radio_control_set_tune(bool enable, int tx_dial_hz, int tone_hz, int rx_dial_hz);
// The same carrier for the amplifier prime, at the least level a sensing amplifier reads where the radio has a
// level (an HL2: docs/architecture/radio.md, Prime an RF-sensing amplifier on a band change); a QMX's is its Tune.
esp_err_t radio_control_set_prime(bool enable, int tx_dial_hz, int tone_hz, int rx_dial_hz);
// Whether the selected radio has that carrier at all: false for none, and for an HL2 on firmware that does not
// transmit on one.
bool radio_control_has_tune(void);
// What has the radio keyed, for the TX watchdog (tx_watchdog.h; docs/architecture/radio.md, The TX watchdog):
// a message from radio_control_begin_tx() to radio_control_end_tx(), Tune and the amplifier prime from
// radio_control_set_tune(true) to (false) or an end_tx(). Set before the radio is told, so a key the radio then
// refused is still timed until the stop its caller sends. The SWR sweep keys through radio_control_swr_io() and
// is bounded by its own run (swr_sweep.h), so it is not counted here.
typedef enum { RADIO_KEYED_NONE = 0, RADIO_KEYED_MESSAGE, RADIO_KEYED_TUNE } radio_keyed_t;
// The key now, and since when (esp_timer's clock, in ms, which no clock set moves) when it is not NONE.
radio_keyed_t radio_control_keyed(int64_t* since_ms);
esp_err_t radio_control_set_time(int hour, int minute, int second);
// Transmit held off, for the length of a firmware update and before any restart the board starts itself
// (main_board.md, Firmware updates). While held nothing keys the radio: radio_control_begin_tx(),
// radio_control_begin_cpfsk_tx(), radio_control_set_tune(true) (Tune's and the amplifier prime's) and the key of
// radio_control_swr_io() (the SWR sweep's) are refused; what un-keys still reaches the radio. A cancel alone holds
// transmission off only to the end of its slot, and autoseq re-arms at once.
void radio_control_hold_tx(bool on);
bool radio_control_tx_held(void);
// Switches the radio off (QMX PS0;), before a restart the board starts itself: a QMX left on through a P4
// restart may not enumerate again until it is switched off and on, a fault of the QMX's (main_board.md,
// Firmware updates). Sent and not waited on; the radio answers nothing and drops its USB within a second.
// Nothing over USB switches it back on. ESP_ERR_NOT_SUPPORTED where the radio has no such command (no can_ps0).
esp_err_t radio_control_power_off(void);
// Hands a radio that makes the waveform itself (an HL2) the symbols still to send, after
// radio_control_begin_tx(): the first of them starts on the air start_in_ms from now, the radio keyed
// key_to_rf_ms before that (tx_key_to_rf_ms(): it takes no less than its own least), and the rest follow at
// the radio's own sample clock. ESP_ERR_NOT_SUPPORTED for a radio keyed tone by tone (a QMX).
esp_err_t radio_control_begin_cpfsk_tx(float base_hz,
                                       const uint8_t* symbols,
                                       size_t symbol_count,
                                       float tone_spacing_hz,
                                       uint32_t samples_per_symbol,
                                       float gaussian_bt,
                                       int start_in_ms,
                                       int key_to_rf_ms);

// What the radio itself has done to a transmission, for one that can end a transmission by itself (an HL2: its
// standing-wave latch, its forward latch, a hot board, samples that fell behind; docs/architecture/hl2.md, Safety).
typedef struct {
    bool stopped;         // it ended the transmission begun last before its last tone
    bool latched;         // it will not transmit again until radio_control_clear_tx_latch()
    const char* reason;   // why it stopped or is latched, for the TX HUD (under 24 characters); NULL when neither
    const char* refusal;  // why it refused the last radio_control_begin_cpfsk_tx(); NULL when it did not
} radio_tx_status_t;
// False, and *out untouched, for a radio that cannot say (a QMX: its lock is radio_control_swr_lock()).
bool radio_control_tx_status(radio_tx_status_t* out);
// The operator's reset of that latch: a CQ, a reply. Nothing for a radio without one.
void radio_control_clear_tx_latch(void);
// Whether a transmission, Tune or a prime may be handed over now. False while what the last one moved is not
// back yet: an HL2 holds a low-pass it moved for 200 ms after the carrier, then puts receive's back and reads
// it (hl2_filter_seq.h), and one handed over before that never keys ("its low-pass was not in line in time").
// True for a radio with nothing to put back.
bool radio_control_tx_settled(void);

// The sweep's radio operations, or NULL when the selected radio cannot sweep
// (no can_swr_sweep). The pointer stays valid for the life of the program. Its key
// is refused while radio_control_hold_tx() is on, for a run already holding the pointer too.
const radio_swr_io_t* radio_control_swr_io(void);

// The SWR-protection lock's operations, or NULL when the selected radio has none (no can_sr).
const radio_swr_lock_t* radio_control_swr_lock(void);

void radio_control_reset_tx_power_swr(void);
void radio_control_poll_tx_power_swr(void);
bool radio_control_get_tx_power_swr(float* power_w, float* swr);

#ifdef __cplusplus
}
#endif
