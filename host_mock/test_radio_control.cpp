// radio_control's dispatcher (components/radio_control/radio_control.cpp): the NONE backend, which the P4 selects
// while the HL2 is the active radio (poe_p4/main/radio_select.cpp), keys and retunes nothing. A fake stands in for
// the QMX's ops table, so the test sees exactly which calls reach a radio.

#include <cstdio>
#include <cstring>

#include "dial_history.h"
#include "radio_control.h"
#include "radio_control_backend.h"
#include "tx_timing.h"
#include "rtc_core.h"

static int g_fails = 0;
static int g_calls = 0;

static void expect(bool ok, const char* msg)
{
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

static bool fake_ready(void) { ++g_calls; return true; }
static esp_err_t fake_ok_freq(int) { ++g_calls; return ESP_OK; }
static int g_tx_dial = 0, g_rx_dial = 0;
static esp_err_t fake_begin_tx(int tx_dial, int, int rx_dial) { ++g_calls; g_tx_dial = tx_dial; g_rx_dial = rx_dial; return ESP_OK; }
static esp_err_t fake_tone(float) { ++g_calls; return ESP_OK; }
static esp_err_t fake_ok(void) { ++g_calls; return ESP_OK; }
static bool g_tune_prime = false;
static esp_err_t fake_tune(bool, int tx_dial, int, int rx_dial, bool prime) { ++g_calls; g_tune_prime = prime; g_tx_dial = tx_dial; g_rx_dial = rx_dial; return ESP_OK; }
static esp_err_t fake_tune_not_yet(bool enable, int, int, int, bool) { ++g_calls; return enable ? ESP_ERR_NOT_FINISHED : ESP_OK; }
static int g_power_offs = 0;
static esp_err_t fake_power_off(void) { ++g_power_offs; return ESP_OK; }
// What keys the radio and what un-keys it, counted apart for the hold (held()).
static int g_keyed = 0, g_unkeyed = 0;
static float g_cpfsk_bt = 0.0f;
static int g_cpfsk_start_in_ms = 0;
static int g_cpfsk_key_to_rf_ms = 0;
static esp_err_t fake_cpfsk(float, const uint8_t*, size_t, float, uint32_t, float bt, int start_in_ms, int key_to_rf_ms)
{
    ++g_keyed;
    g_cpfsk_bt = bt;
    g_cpfsk_start_in_ms = start_in_ms;
    g_cpfsk_key_to_rf_ms = key_to_rf_ms;
    return ESP_OK;
}
static esp_err_t fake_swr_key(void) { ++g_keyed; return ESP_OK; }
static esp_err_t fake_swr_unkey(void) { ++g_unkeyed; return ESP_OK; }
static esp_err_t fake_swr_mode(void) { return ESP_OK; }
static const radio_swr_io_t k_fake_swr_io = [] {
    radio_swr_io_t io = {};
    io.unkey = fake_swr_unkey;
    io.mode_digital = fake_swr_mode;
    io.key = fake_swr_key;
    return io;
}();

// What the fake radio reports (IF;): its frequency, whether it transmits, and how many times that changed.
static int g_radio_hz = 0;
static bool g_radio_tx = false;
static uint32_t g_radio_changes = 0;
static bool fake_get_state(radio_state_t* out)
{
    if (g_radio_hz <= 0) return false;
    out->freq_hz = g_radio_hz;
    out->transmitting = g_radio_tx;
    out->mode = 6;
    out->split = false;
    return true;
}
static uint32_t fake_state_changes(void) { return g_radio_changes; }
static void radio_reports(int hz, bool tx = false)
{
    g_radio_hz = hz;
    g_radio_tx = tx;
    ++g_radio_changes;
}

static const radio_control_capabilities_t k_fake_caps = {true, true, true, true, true, true};
// Not const: dial() takes its state reports away to stand for a radio that cannot report.
static radio_control_ops_t g_fake_qmx = [] {
    radio_control_ops_t ops = {};
    ops.name = "qmx";
    ops.capabilities = &k_fake_caps;
    ops.ready = fake_ready;
    ops.sync_frequency_mode = fake_ok_freq;
    ops.begin_tx = fake_begin_tx;
    ops.set_tone_hz = fake_tone;
    ops.end_tx = fake_ok;
    ops.set_tune = fake_tune;
    ops.begin_cpfsk_tx = fake_cpfsk;
    ops.swr_io = &k_fake_swr_io;
    ops.get_state = fake_get_state;
    ops.state_changes = fake_state_changes;
    ops.power_off = fake_power_off;
    return ops;
}();

const radio_control_ops_t* radio_control_qmx_get_ops(void) { return &g_fake_qmx; }

// The clock is not under test here, and the history only by what is noted and how often.
static int g_history_notes = 0;
static uint32_t g_history_hz = 0;
int64_t rtc_now_ms() { return 0; }
// esp_timer's clock (host_mock/esp_timer.h), which the keyed state is timed on (radio_control_keyed()).
static int64_t g_mono_ms = 0;
int64_t mock_clock_get() { return g_mono_ms; }
void dial_history_note(int64_t, uint32_t hz) { ++g_history_notes; g_history_hz = hz; }

// The dial's history holds what the radio reports, not what was asked for (radio.md, The dial a decode was heard on).
static void dial()
{
    radio_control_set_backend(RADIO_CONTROL_QMX);
    g_history_notes = 0;
    radio_reports(5357000);
    radio_control_dial_tick();
    expect(g_history_notes == 1 && g_history_hz == 5357000, "the radio's report is noted");
    radio_control_dial_tick();
    expect(g_history_notes == 1, "and once: nothing changed since");

    expect(radio_control_sync_frequency_mode(3573000) == ESP_OK, "a tune the radio has no band for still sends");
    expect(g_history_notes == 1, "a radio that reports is not noted where we asked");
    radio_reports(5357000);  // the IF; after the sync: the radio refused FA and stayed
    radio_control_dial_tick();
    expect(g_history_hz == 5357000, "a refused tune leaves the history on the radio's frequency");

    radio_reports(5354000);  // a knob turn, pushed with AI2;
    radio_control_dial_tick();
    expect(g_history_hz == 5354000, "a knob turn is noted");

    g_history_notes = 0;
    expect(radio_control_begin_tx(7047500, 1500, 7074000) == ESP_OK, "a transmission retunes");
    radio_reports(7047500, true);
    radio_control_dial_tick();
    expect(g_history_notes == 0, "the dial a transmission retuned to is not noted");
    radio_control_end_tx();
    radio_reports(7074000);
    radio_control_dial_tick();
    expect(g_history_notes == 1 && g_history_hz == 7074000, "the report back on the receive dial is");

    g_history_notes = 0;
    radio_reports(7074000, true);  // TX on the receive dial: not retuned, still not the operator's
    radio_control_dial_tick();
    expect(g_history_notes == 0, "a report while transmitting is not noted");
    radio_reports(7074000);
    radio_control_dial_tick();
    expect(g_history_notes == 1, "the one after it is");

    g_fake_qmx.get_state = nullptr;
    g_fake_qmx.state_changes = nullptr;
    expect(radio_control_sync_frequency_mode(14074000) == ESP_OK && g_history_hz == 14074000,
           "a radio that cannot report is noted where we set it");
    g_fake_qmx.get_state = fake_get_state;
    g_fake_qmx.state_changes = fake_state_changes;
}

// A transmission that retunes (tx_timing.h tx_plan(); radio.md, TX timing on a QMX): the backend gets both dials, the dispatcher
// says the radio is retuned until end_tx(), and the dial's history, which labels decodes, keeps the receive dial.
static void retune()
{
    radio_control_set_backend(RADIO_CONTROL_QMX);
    g_history_notes = 0;
    expect(radio_control_begin_tx(14074000, 7500, 14074000) == ESP_OK && radio_control_tx_retuned_hz() == 0,
           "a transmission on the receive dial is not a retune");
    radio_control_end_tx();
    expect(radio_control_begin_tx(7047500, 1500, 7074000) == ESP_OK, "40 m's FT4 keys");
    expect(g_tx_dial == 7047500 && g_rx_dial == 7074000, "the backend gets the transmit and receive dials");
    expect(radio_control_tx_retuned_hz() == 7047500, "the radio reads as retuned while it transmits");
    expect(radio_control_end_tx() == ESP_OK && radio_control_tx_retuned_hz() == 0, "and on its receive dial after");
    expect(g_history_notes == 0, "a retune is not noted in the dial's history");

    // A carrier off the receive dial is a retune too, until whichever call ends it.
    expect(radio_control_set_tune(true, 14074000, 1500, 14084000) == ESP_OK && g_tx_dial == 14074000 &&
               g_rx_dial == 14084000 && radio_control_tx_retuned_hz() == 14074000,
           "Tune on a channel off the receive dial: the backend gets both dials, and the radio reads as retuned");
    expect(radio_control_set_tune(false, 0, 0, 0) == ESP_OK && radio_control_tx_retuned_hz() == 0, "and not once it is off");
    expect(radio_control_set_prime(true, 14090000, 1500, 14084000) == ESP_OK && radio_control_tx_retuned_hz() == 14090000 &&
               radio_control_end_tx() == ESP_OK && radio_control_tx_retuned_hz() == 0,
           "nor is a prime's, ended as a transmission is");
    expect(radio_control_set_tune(true, 14084000, 1500, 14084000) == ESP_OK && radio_control_tx_retuned_hz() == 0,
           "a carrier on the receive dial is not a retune");
    radio_control_set_tune(false, 0, 0, 0);
}

// The HL2's backend is a table the board registers (radio_control_backend.h): none registered, the HL2 is no
// radio at all, which is how a build with its transmit left out behaves. Registered, a transmission's symbols,
// start time and pulse reach it, and what it says of itself comes back (docs/architecture/hl2.md, Safety).
static radio_tx_status_t g_hl2_status = {};
static int g_hl2_latch_clears = 0;
static bool fake_hl2_status(radio_tx_status_t* out) { *out = g_hl2_status; return true; }
static void fake_hl2_clear(void) { ++g_hl2_latch_clears; g_hl2_status.latched = false; }

static void hl2_backend()
{
    const uint8_t symbols[4] = {0, 1, 2, 3};
    radio_tx_status_t status = {};
    radio_control_set_backend(RADIO_CONTROL_HL2);
    g_calls = 0;
    expect(!radio_control_ready() && radio_control_begin_tx(14074000, 1500, 14074000) != ESP_OK &&
               radio_control_begin_cpfsk_tx(1500.0f, symbols, 4, 6.25f, 7680, 2.0f, 500, 60) != ESP_OK && g_calls == 0,
           "the HL2 with no table registered is no radio: not ready, nothing keys");
    expect(radio_control_tone_lead_ms() == 0 && !radio_control_tx_status(&status), "it has no tone lead and no status");
    expect(!radio_control_has_tune() && radio_control_set_tune(true, 14074000, 1500, 14074000) == ESP_ERR_INVALID_STATE && g_calls == 0,
           "and no Tune carrier: firmware that does not transmit on an HL2 has none to offer");
    radio_control_end_tx();
    expect(strcmp(radio_control_backend_name(RADIO_CONTROL_HL2), "hl2") == 0, "its name is hl2");

    static radio_control_ops_t hl2 = [] {
        radio_control_ops_t ops = {};
        ops.name = "hl2";
        ops.ready = fake_ready;
        ops.begin_tx = fake_begin_tx;
        ops.end_tx = fake_ok;
        ops.key_up = fake_ok;
        ops.begin_cpfsk_tx = fake_cpfsk;
        ops.tx_status = fake_hl2_status;
        ops.clear_tx_latch = fake_hl2_clear;
        return ops;
    }();
    radio_control_set_hl2_ops(&hl2);
    expect(radio_control_ready(), "registered, it is ready when its table says so");
    expect(radio_control_tone_lead_ms() == kTxToneLeadMs, "its first tone is due 0.5 s into the slot, as every radio's is");
    g_keyed = 0;
    expect(radio_control_begin_tx(14074000, 1500, 14074000) == ESP_OK && radio_control_keyed(nullptr) == RADIO_KEYED_MESSAGE,
           "a transmission begins, and is noted as keyed for the TX watchdog");
    expect(radio_control_begin_cpfsk_tx(1500.0f, symbols, 4, 20.8333f, 2304, 1.0f, 437, 120) == ESP_OK && g_keyed == 1 &&
               g_cpfsk_bt == 1.0f && g_cpfsk_start_in_ms == 437 && g_cpfsk_key_to_rf_ms == 120,
           "its symbols reach the radio with their pulse, when the first is due on the air, and how long ahead of it to key");
    expect(radio_control_key_up() == ESP_OK && radio_control_end_tx() == ESP_OK &&
               radio_control_keyed(nullptr) == RADIO_KEYED_NONE,
           "and its end un-keys it");

    // Tune is the table's to offer: a radio is asked for a carrier only when it has one.
    expect(!radio_control_has_tune() && radio_control_set_tune(true, 14074000, 1500, 14074000) == ESP_ERR_INVALID_STATE,
           "a table with no carrier has no Tune, and is not noted as keyed for one");
    radio_control_set_tune(false, 0, 0, 0);
    hl2.set_tune = fake_tune;
    g_calls = 0;
    expect(radio_control_has_tune() && radio_control_set_tune(true, 14074000, 1500, 14074000) == ESP_OK && g_calls == 1 &&
               radio_control_keyed(nullptr) == RADIO_KEYED_TUNE,
           "one with a carrier has, by the call every radio's Tune is, and the TX watchdog times it as Tune");
    expect(radio_control_set_tune(false, 0, 0, 0) == ESP_OK && g_calls == 2 && radio_control_keyed(nullptr) == RADIO_KEYED_NONE,
           "and takes it off the same way");
    expect(!g_tune_prime && radio_control_set_prime(true, 7074000, 1500, 7074000) == ESP_OK && g_tune_prime &&
               radio_control_keyed(nullptr) == RADIO_KEYED_TUNE,
           "the amplifier prime is the same carrier, asked for as a prime, and timed as Tune");
    expect(radio_control_set_tune(false, 0, 0, 0) == ESP_OK && radio_control_keyed(nullptr) == RADIO_KEYED_NONE,
           "and taken off as Tune is");
    hl2.set_tune = fake_tune_not_yet;
    expect(radio_control_set_tune(true, 14074000, 1500, 7074000) == ESP_ERR_NOT_FINISHED &&
               radio_control_keyed(nullptr) == RADIO_KEYED_NONE && radio_control_tx_retuned_hz() == 0,
           "a radio still changing band keyed nothing: its answer is passed on, and the TX watchdog times nothing");
    hl2.set_tune = fake_tune;

    g_hl2_status = {true, true, "SWR protection", nullptr};
    expect(radio_control_tx_status(&status) && status.stopped && status.latched &&
               strcmp(status.reason, "SWR protection") == 0,
           "what the radio did to a transmission comes back: stopped, latched, and why");
    radio_control_clear_tx_latch();
    expect(g_hl2_latch_clears == 1 && radio_control_tx_status(&status) && !status.latched, "the operator's reset reaches it");

    radio_control_hold_tx(true);
    expect(radio_control_begin_tx(14074000, 1500, 14074000) != ESP_OK &&
               radio_control_begin_cpfsk_tx(1500.0f, symbols, 4, 6.25f, 7680, 2.0f, 500, 60) != ESP_OK,
           "an update's hold refuses an HL2's transmission as it does a QMX's");
    g_calls = 0;
    expect(radio_control_set_tune(true, 14074000, 1500, 14074000) != ESP_OK && g_calls == 0, "and its carrier");
    radio_control_hold_tx(false);

    radio_control_set_backend(RADIO_CONTROL_QMX);
    status = {};
    radio_control_clear_tx_latch();
    expect(!radio_control_tx_status(&status) && g_hl2_latch_clears == 1 && radio_control_tone_lead_ms() == kTxToneLeadMs,
           "a QMX has no such status or latch, and the same 0.5 s");
    expect(radio_control_has_tune(), "a QMX has its own Tune");
    radio_control_set_backend(RADIO_CONTROL_NONE);
    expect(radio_control_tone_lead_ms() == 0 && !radio_control_has_tune(), "no radio, no lead and no Tune");
    radio_control_set_backend(RADIO_CONTROL_QMX);
}

// Transmit held off for an update (main_board.md, Firmware updates): while held, nothing that keys reaches the
// radio and everything that un-keys still does; released, the radio keys again.
static void held()
{
    radio_control_set_backend(RADIO_CONTROL_QMX);
    const uint8_t symbols[4] = {0, 1, 2, 3};
    const radio_swr_io_t* io = radio_control_swr_io();  // taken before the hold, as a running sweep has it
    expect(io && io != &k_fake_swr_io && io->mode_digital == fake_swr_mode && io->unkey == fake_swr_unkey,
           "the sweep is handed the radio's own operations");
    g_keyed = 0;
    expect(io && io->key() == ESP_OK && g_keyed == 1, "and its key reaches the radio");
    expect(radio_control_begin_cpfsk_tx(1500.0f, symbols, 4, 6.25f, 1920, 2.0f, 500, 60) == ESP_OK && g_keyed == 2,
           "a symbol transmission keys");
    expect(radio_control_set_tune(true, 14074000, 1500, 14074000) == ESP_OK, "Tune keys");
    expect(radio_control_begin_tx(7047500, 1500, 7074000) == ESP_OK && radio_control_tx_retuned_hz() == 7047500,
           "a transmission is on the air, retuned, when the hold comes");
    expect(!radio_control_tx_held(), "not held until asked");

    radio_control_hold_tx(true);
    expect(radio_control_tx_held(), "held");
    g_calls = 0;
    g_keyed = 0;
    g_unkeyed = 0;
    expect(radio_control_end_tx() == ESP_OK && g_calls == 1 && radio_control_tx_retuned_hz() == 0,
           "held: the transmission on the air is still ended");
    expect(radio_control_set_tune(false, 0, 0, 0) == ESP_OK && g_calls == 2, "Tune is still switched off");
    expect(io && io->unkey() == ESP_OK && g_unkeyed == 1, "a sweep still un-keys");
    g_calls = 0;
    g_tx_dial = 0;
    expect(radio_control_begin_tx(14074000, 1500, 14074000) != ESP_OK, "held: a transmission is refused");
    expect(radio_control_begin_tx(7047500, 1500, 7074000) != ESP_OK && radio_control_tx_retuned_hz() == 0 &&
               g_tx_dial == 0,
           "and one that would retune leaves the radio where it is");
    expect(radio_control_set_tune(true, 14074000, 1500, 14074000) != ESP_OK, "Tune is refused");
    expect(radio_control_begin_cpfsk_tx(1500.0f, symbols, 4, 6.25f, 1920, 2.0f, 500, 60) != ESP_OK, "a symbol transmission is refused");
    expect(io && io->key() != ESP_OK, "a sweep already running cannot key its next point");
    const radio_swr_io_t* later = radio_control_swr_io();
    expect(later && later->key() != ESP_OK, "nor can a sweep or an amplifier prime started during the hold");
    expect(g_calls == 0 && g_keyed == 0, "nothing that keys reached the radio");
    radio_control_hold_tx(true);
    radio_control_set_backend(RADIO_CONTROL_NONE);
    radio_control_set_backend(RADIO_CONTROL_QMX);
    expect(radio_control_begin_tx(14074000, 1500, 14074000) != ESP_OK && g_calls == 0,
           "and choosing the radio again does not release it");

    // The update failed or was cancelled: the station may transmit again.
    radio_control_hold_tx(false);
    expect(!radio_control_tx_held(), "released");
    expect(radio_control_begin_tx(14074000, 1500, 14074000) == ESP_OK && g_tx_dial == 14074000, "released: a transmission keys");
    radio_control_end_tx();
    expect(radio_control_set_tune(true, 14074000, 1500, 14074000) == ESP_OK, "Tune keys");
    radio_control_set_tune(false, 0, 0, 0);
    g_keyed = 0;
    expect(io && io->key() == ESP_OK && later && later->key() == ESP_OK && g_keyed == 2, "and a sweep keys, old pointer or new");
}

// What has the radio keyed, and since when, for the TX watchdog (tx_watchdog.h; radio.md, The TX watchdog). Timed
// on esp_timer's clock, which a clock set does not move.
static void keyed()
{
    radio_control_set_backend(RADIO_CONTROL_QMX);
    int64_t since = -1;
    expect(radio_control_keyed(&since) == RADIO_KEYED_NONE, "nothing keyed to begin with");

    g_mono_ms = 5000;
    expect(radio_control_begin_tx(14074000, 1500, 14074000) == ESP_OK, "a message keys");
    g_mono_ms = 9000;
    expect(radio_control_keyed(&since) == RADIO_KEYED_MESSAGE && since == 5000, "timed from its begin");
    radio_control_end_tx();
    expect(radio_control_keyed(nullptr) == RADIO_KEYED_NONE, "an end un-keys it");

    g_mono_ms = 20000;
    radio_control_set_tune(true, 14074000, 1500, 14074000);
    g_mono_ms = 21000;
    radio_control_set_tune(true, 14074000, 1500, 14074000);  // pressed again: the carrier never stopped
    expect(radio_control_keyed(&since) == RADIO_KEYED_TUNE && since == 20000, "Tune timed from its first press");
    radio_control_set_tune(false, 0, 0, 0);
    expect(radio_control_keyed(nullptr) == RADIO_KEYED_NONE, "Tune off un-keys it");

    radio_control_set_tune(true, 14074000, 1500, 14074000);
    radio_control_end_tx();
    expect(radio_control_keyed(nullptr) == RADIO_KEYED_NONE, "an end un-keys Tune too");

    // The radio went away keyed: the stop still ends the timing, so the watchdog does not stop it every pass.
    radio_control_begin_tx(14074000, 1500, 14074000);
    radio_control_set_backend(RADIO_CONTROL_NONE);
    expect(radio_control_end_tx() != ESP_OK && radio_control_keyed(nullptr) == RADIO_KEYED_NONE,
           "an end with no radio to reach still un-keys");
    expect(radio_control_begin_tx(14074000, 1500, 14074000) != ESP_OK &&
               radio_control_keyed(nullptr) == RADIO_KEYED_NONE,
           "a refused begin with no radio keys nothing");

    radio_control_set_backend(RADIO_CONTROL_QMX);
    radio_control_hold_tx(true);
    expect(radio_control_set_tune(true, 14074000, 1500, 14074000) != ESP_OK && radio_control_keyed(nullptr) == RADIO_KEYED_NONE,
           "a Tune refused by the hold keys nothing");
    radio_control_hold_tx(false);
}

// The radio switched off before a restart of our own (main_board.md, Firmware updates): only a radio that has the
// command is sent it, and NONE (the HL2) is left alone.
static void power_off()
{
    radio_control_set_backend(RADIO_CONTROL_QMX);
    g_power_offs = 0;
    expect(radio_control_power_off() == ESP_OK && g_power_offs == 1, "the QMX is switched off");
    radio_control_set_backend(RADIO_CONTROL_NONE);
    expect(radio_control_power_off() == ESP_ERR_NOT_SUPPORTED && g_power_offs == 1, "NONE has nothing to switch off");
    radio_control_set_backend(RADIO_CONTROL_QMX);
    g_fake_qmx.power_off = nullptr;
    expect(radio_control_power_off() == ESP_ERR_NOT_SUPPORTED && g_power_offs == 1, "nor a radio without the command");
    g_fake_qmx.power_off = fake_power_off;
}

int main()
{
    keyed();
    power_off();
    radio_control_set_backend(RADIO_CONTROL_QMX);
    expect(radio_control_ready() && radio_control_begin_tx(14074000, 1500, 14074000) == ESP_OK, "the QMX keys");
    radio_control_end_tx();
    retune();
    dial();

    radio_control_set_backend(RADIO_CONTROL_NONE);
    g_calls = 0;
    expect(!radio_control_ready(), "NONE is never ready");
    expect(radio_control_begin_tx(14074000, 1500, 14074000) != ESP_OK, "NONE refuses to key");
    expect(radio_control_begin_tx(7047500, 1500, 7074000) != ESP_OK && radio_control_tx_retuned_hz() == 0,
           "or to retune for a transmission");
    expect(radio_control_set_tone_hz(1500.0f) != ESP_OK, "or to sound a tone");
    expect(radio_control_set_tune(true, 14074000, 1500, 14074000) != ESP_OK, "or to tune");
    expect(radio_control_sync_frequency_mode(14074000) != ESP_OK, "or to retune");
    expect(radio_control_end_tx() != ESP_OK, "and has nothing to un-key");
    radio_config_t cfg;
    expect(!radio_control_get_config(&cfg), "NONE reports no configuration");
    {
        radio_config_t c = {};
        snprintf(c.model, sizeof(c.model), "QMX 60-15m");
        c.band_count = 2;
        c.bands[0] = {60, 1, 0, 1, 0, 0, 4000000, 6000000};
        c.bands[1] = {40, 0, 0, 0, 0, -1, 0, 0};
        c.ptt_is_serial = 0;
        c.rx_outside_bands = -1;
        char text[256];
        radio_config_format(&c, text, sizeof(text));
        expect(strcmp(text, "radio_model=QMX 60-15m\nradio_bands=60 40\nradio_band_tx=1 0\n"
                            "radio_ptt=0100 000?\nradio_ptt_serial=0\nradio_band_hz=4000000-6000000 ?\n"
                            "radio_rx_outside=?\n") == 0,
               "config reply lines: bands, Transmit, the four PTT outputs and the range a band");
        // What a QMX 60-15m tunes to (docs/architecture/radio.md): its bands' ranges, and inside them only the
        // amateur bands unless the radio is set to leave them. `ham` is the caller's word on the dial.
        c.bands[1] = {40, 1, 0, 0, 0, 0, 6000000, 7500000};
        c.rx_outside_bands = 0;
        expect(radio_config_hears(&c, 7074000, true), "hears: a dial in a band");
        expect(!radio_config_hears(&c, 6500000, false), "hears: not between bands, kept to them");
        expect(!radio_config_hears(&c, 9500000, false) && !radio_config_hears(&c, 3999999, false),
               "hears: not outside every range");
        expect(!radio_config_hears(&c, 10100000, true), "hears: not an amateur band the radio has no range for");
        c.rx_outside_bands = 1;
        expect(radio_config_hears(&c, 6500000, false) && radio_config_hears(&c, 4000000, false) &&
                   radio_config_hears(&c, 7500000, false),
               "hears: anywhere in a range, its ends included, when set to leave the bands");
        expect(!radio_config_hears(&c, 7500001, false), "hears: still not outside every range");
        c.rx_outside_bands = -1;
        expect(radio_config_hears(&c, 6500000, false), "hears: a setting not read is not held against the dial");
        c.bands[0].min_hz = c.bands[1].min_hz = 0;
        expect(radio_config_hears(&c, 28074000, true), "hears: ranges not read are not held against it either");
        expect(radio_config_hears(nullptr, 1, false), "hears: nor is no configuration");
        c.bands[1] = {40, 0, 0, 0, 0, -1, 0, 0};
        char small[20];
        const size_t n = radio_config_format(&c, small, sizeof(small));
        expect(n == sizeof(small) - 1 && small[n] == 0, "a short buffer is filled and terminated");
    }
    {
        radio_config_t c = {};
        snprintf(c.model, sizeof(c.model), "QMX 60-15m");
        c.band_count = 0;
        c.ptt_is_serial = -1;
        snprintf(c.settings[RADIO_SETTING_TUNE_PCT], sizeof(c.settings[0]), "50");
        char text[256];
        radio_config_format(&c, text, sizeof(text));
        expect(strstr(text, "\nradio_tune_pct=50\n") != nullptr, "a setting read is its own line");
        snprintf(c.settings[RADIO_SETTING_PA_VOLTS], sizeof(c.settings[0]), "11.5");
        radio_config_format(&c, text, sizeof(text));
        expect(strstr(text, "\nradio_pa_volts=11.5\n") != nullptr, "Max. PA voltage too");
        c.settings[RADIO_SETTING_PA_VOLTS][0] = 0;
        c.settings[RADIO_SETTING_TUNE_PCT][0] = 0;
        radio_config_format(&c, text, sizeof(text));
        expect(strstr(text, "radio_tune_pct") == nullptr, "a setting not read is absent");
        expect(radio_setting_from_key("radio_tune_pct") == RADIO_SETTING_TUNE_PCT, "a setting by its key");
        snprintf(c.settings[RADIO_SETTING_RX_OUTSIDE], sizeof(c.settings[0]), "OFF");
        radio_config_format(&c, text, sizeof(text));
        expect(strstr(text, "\nradio_rx_outside_band=OFF\n") != nullptr &&
                   radio_setting_from_key("radio_rx_outside_band") == RADIO_SETTING_RX_OUTSIDE,
               "RX outside band is a setting, given as the radio's word");
        expect(radio_setting_from_key("radio_bands") == RADIO_SETTING_COUNT &&
                   radio_setting_from_key(nullptr) == RADIO_SETTING_COUNT,
               "anything else is no setting");
        expect(strcmp(radio_setting_key(RADIO_SETTING_TUNE_PCT), "radio_tune_pct") == 0 &&
                   radio_setting_key(RADIO_SETTING_COUNT) == nullptr,
               "a setting's key");
    }
    expect(g_calls == 0, "no call reaches the QMX's ops while NONE is selected");
    const radio_control_capabilities_t* caps = radio_control_get_capabilities();
    expect(caps && !caps->has_swr && !caps->has_wattmeter, "NONE has no capabilities");
    expect(radio_control_get_backend() == RADIO_CONTROL_NONE, "NONE is reported as the backend");

    radio_control_set_backend(RADIO_CONTROL_QMX);
    expect(radio_control_ready() && g_calls > 0, "switching back reaches the QMX again");

    held();
    hl2_backend();

    if (g_fails) {
        fprintf(stderr, "test_radio_control: %d failure(s)\n", g_fails);
        return 1;
    }
    printf("test_radio_control: ok\n");
    return 0;
}
