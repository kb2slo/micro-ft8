// The HL2 as a radio the station transmits with (hl2_radio.h; docs/architecture/hl2.md, Transmit and Safety).
//
// Board glue, and thin: what a transmission is and what ends it is components/hl2_tx, host-tested; the wire
// format is components/hl2_proto. Here is the lock between the two tasks that touch the session (the main loop,
// which begins and stops transmissions through radio_control, and the HL2's task, which asks it for each
// packet), the radio_control table, and the log line a transmission leaves.
//
// Compiled into every image, and called in none built with CONFIG_HL2_TRANSMIT off (poe_p4/main/Kconfig.projbuild).

#include <atomic>
#include <cmath>
#include <cstdio>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "sdkconfig.h"

#include "debug_log.h"
#include "hl2_tx.h"
#include "radio_control_backend.h"
#include "tx_timing.h"
#include "tx_watchdog.h"

#include "hl2_radio.h"
#include "hl2_transport.h"
#include "porta_host.h"

static const char* TAG = "HL2TX";

// Keyed this long before its first RF at the least: the HL2's buffer latency and its own keyed lead-in before
// the tone (hl2_tx.h). And from being handed a transmission to keying: a main-loop pass and a packet or two for
// the session to be asked in, and, for a transmission the low-pass is moved for, the write, its read-back (13 ms
// on a radio, 2026-12-17) and the contacts' settling (hl2_filter_seq.h, 20 ms).
constexpr int kKeyToRfMs = kHl2TxLatencyMs + kHl2TxLeadInMs;
constexpr int kHandoverMs = 60;
constexpr int kTonesWide = 8;  // FT8's eight tones; FT4's four are taken as wide, which only refuses sooner

// A Tune carrier (hl2_tx.h) has to outlast the TX watchdog's cap on Tune, so that it is its caller or the
// watchdog that ends one and never its own length.
static_assert(kHl2TxCarrierMs > kTxWatchdogTuneMs, "a Tune carrier must outlast the watchdog's cap on Tune");
// A carrier's level: the station's Transmit power, and no more than this, which is the least of the station's
// levels at which the HL2's SWR reading is true (measured: docs/architecture/hl2.md, Transmit, Tune). A carrier
// is for reading an antenna, adjusting a tuner or letting an amplifier sense its band, and none of those wants
// the station's whole output held for half a minute. At 0.1 W the reading is 0.07 low at SWR 1.3. Enough, too,
// for the forward latch to be kept (kHl2TxForwardFromMilliwatts).
constexpr int kTuneMaxMilliwatts = 500;
// The amplifier prime's level: the least of the station's levels an RF-sensing amplifier picked its band from, a
// Micro PA100+ (bench, 2026-12-18: 0.1 W switched it, the 2 mW bench level did not). It only has to be sensed, and
// through the amplifier it goes out a fifth as strong as at Tune's level.
constexpr int kPrimeMaxMilliwatts = 100;

static SemaphoreHandle_t s_lock;
static Hl2Tx s_tx;                    // under s_lock
static Hl2TxLevels s_levels;          // under s_lock: what each band and level last read, this stream
static int s_tx_band;                 // under s_lock: the band of the transmission begun last
static Hl2Telemetry s_telemetry;      // under s_lock: as the HL2's task last saw it
static bool s_begun;                  // under s_lock: a transmission was begun and not yet ended by end_tx()
static bool s_carrier;                // under s_lock: the transmission begun last is a Tune carrier
static bool s_sweep_tx;               // under s_lock: or an SWR sweep's (a carrier too)
static uint32_t s_sweep_hz;           // under s_lock: the point the sweep last asked for
static int s_sweep_dial_hz;           // under s_lock: the dial its carrier goes out on; 0: none can
static bool s_sweep_keyed;            // under s_lock: its carrier was begun and not yet taken off
static uint8_t s_tx_filter;           // under s_lock: the low-pass built for the transmission begun last
static const char* s_refusal;         // under s_lock: why the last begin was refused
static std::atomic<bool> s_ready{false};
static std::atomic<uint32_t> s_tx_dial_hz{0};  // the dial of the transmission begun last; 0 before any
static std::atomic<int> s_tx_milliwatts{0};    // the output asked of it

namespace {

struct Lock {
    Lock() { xSemaphoreTake(s_lock, portMAX_DELAY); }
    ~Lock() { xSemaphoreGive(s_lock); }
};

// A fault in the TX HUD's words: at most 24 characters (PORTA_TX_HUD_REASON_MAX).
const char* hud_reason(Hl2TxFault fault)
{
    switch (fault) {
        case Hl2TxFault::None:
            return nullptr;
        case Hl2TxFault::Busy:
            return "HL2 still transmitting";
        case Hl2TxFault::Signal:
            return "signal out of range";
        case Hl2TxFault::SwrLatched:
        case Hl2TxFault::Swr:
            return "SWR protection: latched";  // the page words a latch's stop apart from a QMX's trip
        case Hl2TxFault::NoForward:
            return "no forward power read";
        case Hl2TxFault::Temperature:
            return "HL2 too hot";
        case Hl2TxFault::Inhibited:
            return "TX inhibit input on";
        case Hl2TxFault::Filter:
            return "TX filter not ready";
        case Hl2TxFault::Gap:
            return "samples fell behind";
        case Hl2TxFault::FifoDry:
            return "TX buffer ran dry";
        case Hl2TxFault::Stream:
            return "HL2 stream lost";
    }
    return "HL2 fault";
}

void log_report(const Hl2TxReport& r, float amplitude, Hl2TxLevelRead level_read, bool carrier, bool sweep = false)
{
    // The means over the steady carrier (hl2_tx.h). Under the least forward power the ratio is not read: SWR 0.0.
    const float watts = hl2_power_watts(r.forward_code);
    const float swr = watts >= kHl2TxSwrMinForwardWatts ? hl2_swr(r.forward_code, r.reverse_code) : 0.0f;
    static char line[420];  // the HL2's task alone writes it (hl2_radio_packet(), hl2_radio_stream())
    char hot[48] = "", clipped[40] = "";
    if (r.hot_packets) {
        snprintf(hot, sizeof hot, " (%u packets read over %.0f C)", (unsigned)r.hot_packets, (double)kHl2TxMaxTemperatureC);
    }
    if (r.clipped_packets) {
        snprintf(clipped, sizeof clipped, ", ADC clipped in %u packets", (unsigned)r.clipped_packets);
    }
    const double drive_db = amplitude > 0.0f ? 20.0 * log10((double)amplitude) : 0.0;
    snprintf(line, sizeof line,
             "HL2 %s %s, set to %d mW at %.1f dB: keyed %ld ms ahead, %lu packets, %lu tone samples, start %ld ms late, max gap %lu ms, FIFO %u..%u, "
             "fwd %.0f rev %.0f%s (%.3f W, SWR %.2f), PA %.2f A, %.1f C%s%s%s",
             sweep ? "sweep" : carrier ? "tune" : "tx",
             // A carrier is always ended by its caller: "taken off" is its whole, not a message cut short.
             r.fault != Hl2TxFault::None ? hl2_tx_fault_name(r.fault) : !r.stopped ? "whole" : carrier ? "taken off" : "stopped early",
             s_tx_milliwatts.load(), drive_db, (long)((r.key_to_rf_us + 500) / 1000),
             (unsigned long)r.keyed_packets, (unsigned long)r.tone_samples, (long)(r.start_late_us / 1000),
             (unsigned long)(r.max_gap_us / 1000), (unsigned)(r.fifo_min == UINT16_MAX ? 0 : r.fifo_min),
             (unsigned)r.fifo_max, (double)r.forward_code, (double)r.reverse_code,
             r.power_words_swapped ? " (words swapped)" : "", (double)watts, (double)swr,
             (double)hl2_pa_current_a(r.current_code), (double)r.max_temperature_c, hot, clipped,
             level_read == Hl2TxLevelRead::ReadsLow ? ", power reads low: drive held" : "");
    ESP_LOGI(TAG, "%s", line);
    if (r.fault != Hl2TxFault::None || r.start_late_us >= 1000 || level_read == Hl2TxLevelRead::ReadsLow) {
        debug_log_line(line);
    }
}

// ---- The radio_control table: all main loop -------------------------------------------------------------------

bool op_ready(void)
{
    return s_ready.load();
}

// Takes the dial a transmission is to be on. Under s_lock.
esp_err_t take_tx_dial(int tx_dial_hz, int rx_dial_hz)
{
    s_refusal = nullptr;
    if (!s_ready.load()) {
        return ESP_ERR_INVALID_STATE;
    }
    Hl2Register nco{};
    if (tx_dial_hz <= 0 || !hl2_tx_nco_register(static_cast<uint32_t>(tx_dial_hz), &nco)) {
        s_refusal = "HL2 off the dial";
        return ESP_ERR_INVALID_STATE;
    }
    // The receive filters in line are the ones chosen for the dial the transport has applied; a transmission
    // planned against another would be checked against the wrong filter. The stream applies a band change at
    // its next packet, or once the last transmission has played out (hl2_transport_dial()), so one begun in the
    // same pass of the main loop as the change is refused here until it is: not finished, which a caller that
    // can wait asks again (the amplifier prime, radio_control_backend.h).
    if (static_cast<uint32_t>(rx_dial_hz) != hl2_transport_dial()) {
        s_refusal = "HL2 off the dial";
        return ESP_ERR_NOT_FINISHED;
    }
    s_tx_dial_hz.store(static_cast<uint32_t>(tx_dial_hz));  // only ever one the transmit NCO can take
    return ESP_OK;
}

// Hands the session a transmission on the dial taken, at `milliwatts`: a message's symbols, or a carrier's. Under
// s_lock. Whichever it is, it is checked against the low-pass in line, sent at the amplitude that level last read
// on this band, and guarded by everything in the session (docs/architecture/hl2.md, Safety).
esp_err_t begin_waveform(float base_hz, const uint8_t* symbols, size_t symbol_count, float tone_spacing_hz,
                         uint32_t samples_per_symbol, float gaussian_bt, int start_in_ms, int key_to_rf_ms,
                         int milliwatts, bool carrier, bool sweep = false)
{
    s_refusal = nullptr;
    // Where the signal sits, in whole hertz and rounded outwards (a float cannot hold a 28 MHz frequency to 1 Hz).
    const int64_t tx_dial_hz = s_tx_dial_hz.load();
    const int64_t low_hz = tx_dial_hz + static_cast<int64_t>(floorf(base_hz));
    const int64_t high_hz = tx_dial_hz + static_cast<int64_t>(ceilf(base_hz + kTonesWide * tone_spacing_hz));
    // The low-pass built for there has to be in line before it keys. Receive's is, for a transmission on the band
    // it was chosen for; with receivers on two bands that is the higher band's, and for the lower the transport
    // moves the low-pass, reads the relays back and moves it back afterwards (hl2_filter_seq.h). It is asked
    // here and answers at each packet (hl2_radio_packet()): a transmission whose low-pass is not in line when it
    // is due to key never keys (hl2_tx.h, Hl2TxFault::Filter).
    const uint8_t filter =
        tx_dial_hz == 0 || low_hz <= 0 || high_hz > UINT32_MAX
            ? 0
            : hl2_n2adr_transmit_filter(static_cast<uint32_t>(low_hz), static_cast<uint32_t>(high_hz));
    if (filter == 0) {
        s_refusal = "no TX filter here";
        ESP_LOGW(TAG, "refused: no low-pass is built for %lld to %lld Hz", (long long)low_hz, (long long)high_hz);
        return ESP_ERR_INVALID_ARG;
    }
    Hl2TxRequest request{};
    request.symbols = symbols;
    request.n_symbols = static_cast<int>(symbol_count);
    request.base_hz = base_hz;
    request.samples_per_symbol = samples_per_symbol;
    request.bt = gaussian_bt;
    const int64_t now_us = esp_timer_get_time();
    request.first_tone_us = now_us + static_cast<int64_t>(start_in_ms) * 1000;
    // Keyed (which is when the HL2 grounds its amplifier-keying output) the gap asked for ahead of RF: the
    // latency is part of it, the rest is keyed silence. The session takes no less than its own least.
    request.lead_in_ms = key_to_rf_ms - kHl2TxLatencyMs;
    // The level as it stands now, under this build's cap: this transmission's from start to end, whatever the
    // setting is changed to meanwhile. Its amplitude is what the last transmission on this band at this level
    // read it should be (hl2_tx.h, Hl2TxLevels).
    const int band = hl2_tx_band(static_cast<uint32_t>(low_hz));
    request.amplitude = hl2_tx_level_amplitude(&s_levels, band, milliwatts);
    request.milliwatts = milliwatts;
    request.sweep = sweep;
    const Hl2TxFault fault = hl2_tx_begin(&s_tx, request, s_telemetry, now_us);
    if (fault != Hl2TxFault::None) {
        s_refusal = hud_reason(fault);
        ESP_LOGW(TAG, "refused: %s", hl2_tx_fault_name(fault));
        return ESP_FAIL;
    }
    s_begun = true;
    s_carrier = carrier;
    s_sweep_tx = sweep;
    s_tx_filter = filter;
    // In line by the time it keys: the first tone less the keyed time ahead of it.
    hl2_transport_tx_filter(filter, start_in_ms - key_to_rf_ms);
    s_tx_band = band;
    s_tx_milliwatts.store(milliwatts);
    return ESP_OK;
}

esp_err_t op_begin_tx(int tx_dial_hz, int /*tx_base_hz*/, int rx_dial_hz)
{
    Lock lock;
    return take_tx_dial(tx_dial_hz, rx_dial_hz);
}

esp_err_t op_begin_cpfsk_tx(float base_hz, const uint8_t* symbols, size_t symbol_count, float tone_spacing_hz,
                            uint32_t samples_per_symbol, float gaussian_bt, int start_in_ms, int key_to_rf_ms)
{
    if (symbol_count == 0) {
        return ESP_OK;  // armed so late that no tone is left to send
    }
    Lock lock;
    return begin_waveform(base_hz, symbols, symbol_count, tone_spacing_hz, samples_per_symbol, gaussian_bt, start_in_ms,
                          key_to_rf_ms, porta_p4_station_hl2_power_mw(), false);
}

// The waveform ends by itself, on zeros: there is no carrier to take off before PTT. Answering OK gives the
// scheduler its tail before end_tx(), in which the last samples sent are still being played.
esp_err_t op_key_up(void)
{
    return ESP_OK;
}

esp_err_t op_end_tx(void)
{
    Lock lock;
    hl2_tx_stop(&s_tx);
    s_begun = false;
    // The transmit NCO stays where it is: a stopped transmission is still ramping down on it.
    return ESP_OK;
}

// Tune, and the amplifier prime's pulse: a carrier at the dial plus the tone until it is taken off. It is a
// transmission like any other to the session, so it is keyed as far ahead of its RF as a message is (the
// operator's minimum TX delay, or the HL2's own, whichever is more: tx_timing.h) and stopped by the same faults,
// which radio_control_tx_status() then reports.
esp_err_t op_set_tune(bool enable, int tx_dial_hz, int tone_hz, int rx_dial_hz, bool prime)
{
    if (!enable) {
        return op_end_tx();
    }
    Lock lock;
    // The carrier's dial may be another band's than the receivers' first (Tune on that band's channel, or the
    // amplifier prime on the band of the transmission it is for: porta_host.cpp), as a reply's
    // is: its low-pass is moved for it the same way (begin_waveform()).
    const esp_err_t err = take_tx_dial(tx_dial_hz, rx_dial_hz);
    if (err != ESP_OK) {
        return err;
    }
    const int operator_ms = porta_p4_station_tx_min_delay_ms();
    const int setting = porta_p4_station_hl2_power_mw();
    const int most = prime ? kPrimeMaxMilliwatts : kTuneMaxMilliwatts;
    return begin_waveform(static_cast<float>(tone_hz), kHl2TxCarrierSymbols, kGfskTxMaxSymbols,
                          48000.0f / kHl2TxCarrierSamplesPerSymbol, kHl2TxCarrierSamplesPerSymbol, kGfskTxBtFt8,
                          tune_start_to_rf_ms(operator_ms, kKeyToRfMs, kHandoverMs),
                          tx_key_to_rf_ms(operator_ms, kKeyToRfMs),
                          setting < most ? setting : most, true);
}

bool op_get_tx_power_swr(float* power_w, float* swr)
{
    Lock lock;
    return hl2_tx_power_swr(&s_tx, power_w, swr);
}

bool op_tx_status(radio_tx_status_t* out)
{
    Lock lock;
    const Hl2TxFault fault = s_begun ? s_tx.report.fault : Hl2TxFault::None;
    out->stopped = fault != Hl2TxFault::None;
    out->latched = s_tx.swr_latched || s_tx.forward_latched;
    out->reason = out->stopped             ? hud_reason(fault)
                  : s_tx.swr_latched       ? hud_reason(Hl2TxFault::SwrLatched)
                  : s_tx.forward_latched   ? hud_reason(Hl2TxFault::NoForward)
                                           : nullptr;
    out->refusal = s_refusal;
    return true;
}

void op_clear_tx_latch(void)
{
    Lock lock;
    if (s_tx.swr_latched || s_tx.forward_latched) {
        const char* line = s_tx.swr_latched ? "HL2 SWR latch cleared by the operator" : "HL2 forward latch cleared by the operator";
        ESP_LOGW(TAG, "%s", line);
        debug_log_line(line);
    }
    hl2_tx_clear_latches(&s_tx);
}

// ---- The SWR sweep's operations (radio_control.h, radio_swr_io_t; docs/architecture/radio.md, The SWR sweep on
// the main board): all main loop -----------------------------------------------------------------------------------
//
// A band is one carrier through the session, as Tune's is, at Tune's level, with the latches not set by it and
// taken off by the session when no point is begun for 1.5 s (hl2_tx.h, kHl2TxSweepHoldMs). It is moved from point
// to point under the key, so the T/R relay and the low-pass switch once a band and not once a point. The
// receivers stay where they are: the low-pass is moved for a carrier off their band and back after it, as for
// Tune there. The sweep asks for a frequency, asks what the radio is on, keys, and asks for the ratio: the HL2
// has nothing to ask, so each answer is what the session holds.

constexpr float kSweepToneHz = 1500.0f;
// The carrier, tone to tone: its one tone and the waveform's width on top (begin_waveform()).
constexpr int kSweepWideHz = 32;
// The least Transmit power a sweep runs at: 0.1 W put 0.056 W through the meter on the bench (2026-12-18), just
// over what a ratio is read from; the bench level below it puts out nothing the meter reads.
constexpr int kSweepMinMilliwatts = 100;

// The dial a carrier at `hz` goes out on, the carrier placed where a low-pass covers it
// (hl2_n2adr_carrier_low_hz()). 0: no low-pass is built for there, or the transmit NCO cannot reach it.
int sweep_dial_hz(uint32_t hz)
{
    const uint32_t low = hl2_n2adr_carrier_low_hz(hz, kSweepWideHz);
    const int dial = static_cast<int>(low) - static_cast<int>(kSweepToneHz);
    Hl2Register nco{};
    return low != 0 && dial > 0 && hl2_tx_nco_register(static_cast<uint32_t>(dial), &nco) ? dial : 0;
}

// The low-pass a carrier on `dial` goes through, as begin_waveform() works it out; 0 for no dial.
uint8_t sweep_filter(int dial)
{
    const uint32_t low = static_cast<uint32_t>(dial) + static_cast<uint32_t>(kSweepToneHz);
    return dial > 0 ? hl2_n2adr_transmit_filter(low, low + kSweepWideHz) : 0;
}

// The sweep's carrier is on, begun here and not yet ended by the radio. Under s_lock.
bool sweep_carrier_on(void)
{
    return s_sweep_keyed && s_sweep_tx && s_tx.state != Hl2TxState::Idle && !s_tx.stopping;
}

esp_err_t sweep_unkey(void)
{
    Lock lock;
    hl2_tx_stop(&s_tx);
    s_begun = false;
    s_sweep_keyed = false;
    return ESP_OK;
}

esp_err_t sweep_nothing(void)
{
    return ESP_OK;
}

void sweep_clear_replies(void) {}

// The point to read next. Under a carrier it is moved there, by the transmit NCO alone (hl2_radio_registers()
// gives every packet the dial held here), and the point's reading starts again: the HL2 moves cleanly under a
// carrier and its power words follow within 0.15 s (bench, 2026-12-18; hl2.md, Transmit). Where the carrier
// cannot go on as it is, a frequency with no low-pass or another's, it is taken off first, so no relay moves
// under RF: the sweep's key then begins another.
esp_err_t sweep_set_frequency(int hz)
{
    Lock lock;
    s_sweep_hz = hz > 0 ? static_cast<uint32_t>(hz) : 0;
    s_sweep_dial_hz = sweep_dial_hz(s_sweep_hz);
    if (!sweep_carrier_on()) {
        return ESP_OK;
    }
    if (s_sweep_dial_hz != 0 && sweep_filter(s_sweep_dial_hz) == s_tx_filter) {
        s_tx_dial_hz.store(static_cast<uint32_t>(s_sweep_dial_hz));
        hl2_tx_sweep_point(&s_tx, esp_timer_get_time());
    } else {
        hl2_tx_stop(&s_tx);
        s_begun = false;
        s_sweep_keyed = false;
    }
    return ESP_OK;
}

// What the radio is on: the point asked for, or 0 where no carrier can go out, which the sweep takes as the
// radio's refusal of that frequency. Unanswered once the sweep's carrier has ended by itself (heat, the
// inhibit input, the stream): the sweep counts a silent radio and ends. Unanswered too while a carrier taken off
// is still playing out, so the next is not begun into it.
bool sweep_frequency_reply(int* hz)
{
    Lock lock;
    if (s_sweep_keyed ? !sweep_carrier_on() : s_tx.state != Hl2TxState::Idle) {
        return false;
    }
    *hz = s_sweep_dial_hz ? static_cast<int>(s_sweep_hz) : 0;
    return true;
}

// Asked at every point: the carrier begun at a range's first, and nothing more while it is on.
esp_err_t sweep_key(void)
{
    Lock lock;
    if (s_sweep_dial_hz == 0) {
        return ESP_ERR_INVALID_STATE;
    }
    if (sweep_carrier_on()) {
        return ESP_OK;
    }
    const esp_err_t err = take_tx_dial(s_sweep_dial_hz, porta_p4_station_freq_hz());
    if (err != ESP_OK) {
        return err;
    }
    const int operator_ms = porta_p4_station_tx_min_delay_ms();
    const int setting = porta_p4_station_hl2_power_mw();
    const esp_err_t begun =
        begin_waveform(kSweepToneHz, kHl2TxCarrierSymbols, kGfskTxMaxSymbols, 48000.0f / kHl2TxCarrierSamplesPerSymbol,
                       kHl2TxCarrierSamplesPerSymbol, kGfskTxBtFt8, tune_start_to_rf_ms(operator_ms, kKeyToRfMs, kHandoverMs),
                       tx_key_to_rf_ms(operator_ms, kKeyToRfMs), setting < kTuneMaxMilliwatts ? setting : kTuneMaxMilliwatts,
                       true, true);
    s_sweep_keyed = begun == ESP_OK;
    return begun;
}

// The ratio in hundredths, of the point in hand alone, once the meter has settled on it (hl2_tx_sweep_point_swr()).
// Unanswered until then, and for a carrier under the forward power a ratio is read from.
bool sweep_swr_reply(int* hundredths)
{
    Lock lock;
    float watts = 0.0f, swr = 0.0f;
    if (!sweep_carrier_on() || !hl2_tx_sweep_point_swr(&s_tx, &watts, &swr)) {
        return false;
    }
    *hundredths = static_cast<int>(lroundf(swr * 100.0f));
    return true;
}

// The receivers never moved, so there is no dial to put back: the carrier off is all of it.
esp_err_t sweep_restore(int /*hz*/)
{
    return sweep_unkey();
}

// A set latch refuses every carrier, a sweep's included, and the bench level is under what the filter board's
// meter reads a ratio from (hl2_tx.h, kHl2TxSwrMinForwardWatts): said before the sweep starts, since once it
// has, either is only a radio that never answers.
const char* sweep_refusal(void)
{
    Lock lock;
    if (s_tx.swr_latched || s_tx.forward_latched) {
        return "the radio's protection is latched: reset it";
    }
    if (porta_p4_station_hl2_power_mw() < kSweepMinMilliwatts) {
        return "Transmit power is too low to read";
    }
    return nullptr;
}

const radio_swr_io_t k_swr_io = {
    .unkey = sweep_unkey,
    .mode_digital = sweep_nothing,
    .set_frequency = sweep_set_frequency,
    .query_frequency = sweep_nothing,
    .key = sweep_key,
    .query_swr = sweep_nothing,
    .frequency_reply = sweep_frequency_reply,
    .swr_reply = sweep_swr_reply,
    .clear_replies = sweep_clear_replies,
    .restore = sweep_restore,
    .refusal = sweep_refusal,
    .holds_key = true,
};

const radio_control_capabilities_t k_capabilities = {
    .has_wattmeter = true,
    .has_swr = true,
    .can_set_time = false,
    .audio_is_uac = false,
    .can_swr_sweep = true,
    .can_ps0 = false,
    .can_sr = false,
    .key_to_rf_ms = kKeyToRfMs,
    .handover_ms = kHandoverMs,
};

// No CAT state: docs/roadmap/hl2-support.md, Parity.
const radio_control_ops_t k_ops = [] {
    radio_control_ops_t ops = {};
    ops.name = "hl2";
    ops.capabilities = &k_capabilities;
    ops.ready = op_ready;
    ops.begin_tx = op_begin_tx;
    ops.end_tx = op_end_tx;
    ops.key_up = op_key_up;
    ops.set_tune = op_set_tune;
    ops.get_tx_power_swr = op_get_tx_power_swr;
    ops.begin_cpfsk_tx = op_begin_cpfsk_tx;
    ops.tx_status = op_tx_status;
    ops.tx_settled = hl2_transport_filter_idle;
    ops.clear_tx_latch = op_clear_tx_latch;
    ops.swr_io = &k_swr_io;
    return ops;
}();

}  // namespace

void hl2_radio_start(void)
{
    if (!kHl2TransmitBuilt || s_lock) {
        return;
    }
    s_lock = xSemaphoreCreateMutex();
    if (!s_lock) {
        ESP_LOGE(TAG, "no lock: the HL2 will not transmit");
        return;
    }
    hl2_tx_init(&s_tx);
    hl2_tx_levels_init(&s_levels);
    radio_control_set_hl2_ops(&k_ops);
    char line[96];
    snprintf(line, sizeof line, "HL2 transmit is built in: %d mW at most", kHl2TxMaxMilliwatts);
    ESP_LOGW(TAG, "%s", line);
    debug_log_line(line);
}

int hl2_radio_tx_low_mw(void)
{
    if (!s_lock) {
        return 0;
    }
    // The band the station is on now and the level it holds now: what read low on another band, or at a level
    // since changed, is not said of this one.
    const int band = hl2_tx_band(hl2_transport_dial());
    const int milliwatts = porta_p4_station_hl2_power_mw();
    Lock lock;
    return hl2_tx_level_low(&s_levels, band, milliwatts);
}

bool hl2_radio_registers(uint32_t station_dial_hz, Hl2Register* tx_nco, Hl2Register* drive, Hl2Register* buffer,
                         Hl2Register* tx_lna)
{
    // The transmission's dial was checked when it began (op_begin_tx()); the station's may be one the HL2 cannot
    // transmit on, and a register left unmade would go out as a write of zeros to register 0. The station's is
    // asked of every packet, whatever the last transmission's was: on such a dial the radio is not ready.
    Hl2Register station{};
    if (!hl2_tx_nco_register(station_dial_hz, &station)) {
        return false;
    }
    const uint32_t tx_dial_hz = s_tx_dial_hz.load();
    return hl2_tx_nco_register(tx_dial_hz ? tx_dial_hz : station_dial_hz, tx_nco) &&
           hl2_tx_drive_register(kHl2TxDriveStep, drive) && hl2_tx_buffer_register(kHl2TxLatencyMs, kHl2TxHangMs, buffer) &&
           hl2_tx_lna_register(kHl2TxReceiveGainDb, tx_lna);
}

bool hl2_radio_packet(int64_t now_us, const Hl2Telemetry& telemetry, uint8_t filters_in_line, int16_t* iq, bool* busy)
{
    *busy = false;
    if (!s_lock) {
        return false;
    }
    bool keyed = false, ended = false, carrier = false, sweep = false;
    Hl2TxReport report{};
    float amplitude = 0.0f;
    Hl2TxLevelRead level_read = Hl2TxLevelRead::NotRead;
    {
        Lock lock;
        s_telemetry = telemetry;
        const Hl2TxState before = s_tx.state;
        keyed = hl2_tx_packet(&s_tx, now_us, telemetry, iq, (filters_in_line & 0x3F) == s_tx_filter);
        *busy = s_tx.state != Hl2TxState::Idle;
        ended = before != Hl2TxState::Idle && s_tx.state == Hl2TxState::Idle;  // sent whole, or ended by a fault
        if (ended) {
            report = s_tx.report;
            amplitude = s_tx.amplitude;
            carrier = s_carrier;
            sweep = s_sweep_tx;
            level_read = hl2_tx_level_note(&s_levels, s_tx_band, s_tx_milliwatts.load(), amplitude, report);
        }
    }
    if (!s_ready.load() && (telemetry.seen & 0x02) && telemetry.temperature_code != 0) {
        s_ready.store(true);
    }
    if (ended) {
        log_report(report, amplitude, level_read, carrier, sweep);
    }
    return keyed;
}

void hl2_radio_stream(bool up)
{
    if (!s_lock) {
        return;
    }
    bool ended = false, carrier = false, sweep = false;
    Hl2TxReport report{};
    float amplitude = 0.0f;
    {
        Lock lock;
        s_ready.store(false);  // up: until this stream has reported a temperature (hl2_radio_packet())
        s_telemetry = Hl2Telemetry{};
        if (!up && s_tx.state != Hl2TxState::Idle) {
            hl2_tx_stream_lost(&s_tx);
            ended = true;
            report = s_tx.report;
            amplitude = s_tx.amplitude;
            carrier = s_carrier;
            sweep = s_sweep_tx;
        }
        if (up) {
            hl2_tx_levels_init(&s_levels);  // this stream's HL2 may be another unit, or on another supply
        }
    }
    if (ended) {
        ESP_LOGW(TAG, "HL2 stream stopped under a transmission");
        log_report(report, amplitude, Hl2TxLevelRead::NotRead, carrier, sweep);
    }
}
