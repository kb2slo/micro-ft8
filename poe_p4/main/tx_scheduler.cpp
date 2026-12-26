#include "tx_scheduler.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "amp_band_prime.h"
#include "callsign_hashtable.h"
#include "debug_log.h"
#include "decode_pipeline.h"
#include "decode_tx_state.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "ft8_tx_slot.h"
#include "ft8/constants.h"
#include "ft8/encode.h"
#include "ft8/message.h"
#include "porta_host.h"
#include "protocol.h"
#include "radio_control.h"
#include "radio_ta_format.h"
#include "rtc_core.h"
#include "tx_offset.h"
#include "tx_timing.h"
#include "swr_sweep.h"
#include "station_channel.h"
#include "swr_trip.h"
#include "tx_watchdog.h"

// The protocol a transmission goes out in is its autoseq entry's (AutoseqTxEntry::mode), not a station-wide
// one: FT8, or FT4 beside it (docs/architecture/autoseq.md, The slot cycle).
static const ProtocolConfig *proto_of(RxMode mode) {
    return mode == RxMode::FT4 ? &kProtocolFT4 : &kProtocolFT8;
}

void log_rxtx_line(char dir, int snr, int offset_hz, const std::string &text, int repeat_counter);

static const char *TAG = "tx_sched";

static volatile bool s_qso_xmit = false;
static int s_target_slot_parity = 0;
static AutoseqTxEntry s_pending_tx;
static bool s_pending_tx_valid = false;
static int s_last_slot_parity = -1;

static uint8_t s_tx_tones[FT4_NN];
static int s_tx_tone_idx = 0;
static int s_tx_base_hz = 1500;
static int64_t s_tx_slot_start_ms = 0;
// When the transmission before this one started, 0 before any: a trip's log line says how long the radio was idle.
static int64_t s_prev_tx_start_ms = 0;
static int64_t s_this_tx_start_ms = 0;
static int64_t s_tx_next_tone_time = 0;
// First tone is due this long after the slot boundary (radio_control_tone_lead_ms()).
static int s_tx_lead_ms = 0;
// After the last tone: TA0; has keyed down and RX; follows at this time.
static bool s_tx_keyed_down = false;
static int64_t s_tx_rx_at_ms = 0;
static int64_t s_tx_slot_idx = 0;
// The protocol of the transmission on the air, or of the last one.
static const ProtocolConfig *s_tx_proto = &kProtocolFT8;
static bool s_tx_cancel_requested = false;
// The end of the slot a cancel landed in; the trigger will not start a TX before it. A time, not a slot
// index, so it holds whichever mode is armed next.
static int64_t s_tx_cancel_until_ms = 0;
// The slot whose skip the TX HUD shows as Not keyed, and why (tx_scheduler_hud_not_keyed_reason()).
static int64_t s_not_keyed_until_ms = 0;
static std::string s_not_keyed_reason;
// The end of the slot tx_start() skipped; the trigger will not try again before it.
static int64_t s_tx_skip_until_ms = 0;
static int s_tx_last_ta_int = -1;
static int s_tx_last_ta_frac = -1;

// SWR protection (docs/architecture/radio.md, SWR protection trips on a QMX). Whether the
// radio answers SR; is learned at each CAT connect.
enum class SrProbe { Idle, Waiting, Yes, No };
static SrProbe s_sr_probe = SrProbe::Idle;
static bool s_sr_was_ready = false;
static int64_t s_sr_probe_deadline_ms = 0;
static constexpr int64_t kSrProbeMs = 1000;
// A QMX that answers SR; has left it unanswered in the first second of a reconnect (bench,
// 2026-11-14), so it is asked this many times before the radio is taken to have no lock.
static constexpr int kSrProbeTries = 5;
static int s_sr_probe_tries = 0;
static bool s_sr_readback_pending = false;
static SwrTrip s_swr_trip;
static bool s_swr_operator_start_pending = false;
static bool s_swr_operator_clear_anyway = false;
// Slot a trip, a Tune trip or the TX watchdog ended a transmission in; the TX HUD shows why for the rest of it.
static int64_t s_abort_until_ms = 0;
static const char *s_abort_reason = nullptr;
static constexpr const char *kSwrReason = "SWR protection";
// Why slots are skipped while s_swr_trip.stopped: the QMX's lock, or what an HL2 said ended its transmissions.
static const char *s_stopped_reason = kSwrReason;
// The TX HUD reason (PORTA_TX_HUD_REASON_MAX, 24): the radio bar reads "TX aborted · keyed too long".
static constexpr const char *kWatchdogReason = "keyed too long";

// The policy is tx_offset_resolve() (tx_offset.h); a QSO's first roll is kept on its entry.
static int resolve_tx_offset(const AutoseqTxEntry &e) {
    TxOffsetIn in;
    in.src = porta_p4_station_offset_src();
    in.cursor_hz = porta_p4_station_offset_hz();
    in.rx_offset_hz = e.offset_hz;
    in.is_cq = e.text.rfind("CQ ", 0) == 0;
    in.held_hz = e.held_offset_hz;
    in.random = esp_random();
    const TxOffsetOut out = tx_offset_resolve(in);
    if (out.hold) {
        autoseq_hold_tx_offset(e.entry_id, out.offset_hz);
    }
    return out.offset_hz;
}

void arm_pending_tx(const AutoseqTxEntry &pending) {
    // A prior TX_CANCEL (e.g. Operate band change) must not abort this new
    // arm — field-hit B68: first beacon TX died at tone 0, second succeeded.
    // A TX still on air keeps its pending cancel.
    if (!decode_tx_state_get_tx_active()) {
        s_tx_cancel_requested = false;
    }
    s_qso_xmit = true;
    s_target_slot_parity = pending.slot_id & 1;
    s_pending_tx = pending;
    s_pending_tx.offset_hz = resolve_tx_offset(s_pending_tx);
    s_pending_tx_valid = true;
}

void tx_scheduler_arm_from_autoseq(void) {
    if (decode_tx_state_get_tx_active()) {
        return;
    }
    AutoseqTxEntry pending;
    if (autoseq_fetch_pending_tx(pending)) {
        arm_pending_tx(pending);
        ESP_LOGI(TAG, "TX ready: %s parity=%d", pending.text.c_str(), s_target_slot_parity);
    }
}

void tx_scheduler_rearm(void) {
    // A TX on the air finishes as armed; its tick re-arms from the queue.
    if (decode_tx_state_get_tx_active()) {
        return;
    }
    AutoseqTxEntry pending;
    if (autoseq_fetch_pending_tx(pending)) {
        arm_pending_tx(pending);
    } else {
        s_qso_xmit = false;
        s_pending_tx_valid = false;
    }
}

bool tx_scheduler_call_cq(RxChannel channel) {
    tx_scheduler_swr_operator_start(false);
    const int64_t now_ms = rtc_now_ms();
    const int slot_period = proto_of(channel.mode)->slot_time_ms;  // the CQ's channel's mode's slots
    const int64_t slot_idx = now_ms / slot_period;
    const int slot_ms = (int)(now_ms % slot_period);
    // The slot under way can still be keyed inside the trigger's window
    // (check_slot_boundary()), unless the trigger refuses it.
    const bool keyable = slot_ms < (slot_period * 4 / 15) && !decode_tx_state_get_tx_active() &&
                         now_ms >= s_tx_cancel_until_ms && now_ms >= s_tx_skip_until_ms;
    if (!autoseq_call_cq(channel, autoseq_cq_parity(channel, (int)(slot_idx & 1), keyable))) {
        return false;
    }
    tx_scheduler_rearm();
    return true;
}

int tx_scheduler_target_parity(void) {
    return s_target_slot_parity;
}

void tx_scheduler_cancel(void) {
    // Autoseq still holds the entry and the next tick re-arms it. Without
    // this it restarted in the same slot as a late start whenever the cancel
    // came in its first 4/15 -- on the old band, so a band change found a TX
    // on air and could not retune.
    {
        // The rest of the slot it landed in: the transmission's own, or the armed entry's.
        const ProtocolConfig *p = decode_tx_state_get_tx_active() ? s_tx_proto
                                  : s_pending_tx_valid               ? proto_of(s_pending_tx.channel.mode)
                                                                     : &kProtocolFT8;
        const int64_t now_ms = rtc_now_ms();
        s_tx_cancel_until_ms = (now_ms / p->slot_time_ms + 1) * p->slot_time_ms;
    }
    s_qso_xmit = false;
    if (!decode_tx_state_get_tx_active()) {
        // Idle/armed: drop the pending TX now. Do not leave
        // s_tx_cancel_requested sticky for a later arm (band-change cancel
        // then beacon Even was the B68 repro).
        s_pending_tx_valid = false;
        s_tx_cancel_requested = false;
    } else {
        s_tx_cancel_requested = true;
    }
    // End the radio TX now, not on tx_tick()'s next call noticing
    // s_tx_cancel_requested.
    if (radio_control_ready()) {
        radio_control_end_tx();
    }
}

bool tx_scheduler_on_air_channel(RxChannel *out) {
    if (!decode_tx_state_get_tx_active() || !s_pending_tx_valid) {
        return false;
    }
    *out = s_pending_tx.channel;
    return true;
}

// A radio handed the whole waveform (radio_control_begin_cpfsk_tx(), an HL2), not keyed tone by tone.
static bool radio_takes_waveform(void) {
    return radio_control_get_capabilities()->handover_ms > 0;
}

// How long the radio is keyed before its first RF: the operator's TX delay, or what the radio needs for itself,
// whichever is more (tx_timing.h). The same rule for every radio.
static int tx_key_to_rf(void) {
    return tx_key_to_rf_ms(porta_p4_station_tx_min_delay_ms(), radio_control_get_capabilities()->key_to_rf_ms);
}

// What the radio said when it refused to begin, or `otherwise`. While transmit is held the radio is never asked,
// so what it said last is about an earlier slot.
static std::string radio_refusal(const std::string &otherwise) {
    radio_tx_status_t status = {};
    const bool said = !radio_control_tx_held() && radio_control_tx_status(&status) && status.refusal;
    return said ? std::string(status.refusal) : otherwise;
}

// The least gap from starting a transmission to its RF: keyed that long ahead (tx_key_to_rf()), after however
// long the radio takes to key once it is handed the transmission. For a QMX that is the operator's TX delay from
// TX; to the first TA; an HL2 keys itself, and is handed the transmission that much earlier.
static int tx_min_delay_ms(void) {
    if (radio_control_tone_lead_ms() <= 0) {
        return 0;
    }
    const radio_control_capabilities_t *caps = radio_control_get_capabilities();
    return tx_start_to_rf_ms(porta_p4_station_tx_min_delay_ms(), caps->key_to_rf_ms, caps->handover_ms);
}

static void tx_send_ta(float tone_hz) {
    int ta_int = 0;
    int ta_frac = 0;
    radio_ta_parts(tone_hz, &ta_int, &ta_frac);
    if (ta_int == s_tx_last_ta_int && ta_frac == s_tx_last_ta_frac) {
        return;
    }
    if (radio_control_set_tone_hz(tone_hz) == ESP_OK) {
        s_tx_last_ta_int = ta_int;
        s_tx_last_ta_frac = ta_frac;
    }
}

// Started: the radio is keyed and TX is active. Skipped: the slot could not be
// keyed; nothing was recorded, so it is not counted and the entry stays armed.
// EncodeFailed: nothing was keyed, but the try is charged (a message that can
// never encode must not loop forever).
enum class TxStart { Started, Skipped, EncodeFailed };

static TxStart tx_start(int skip_tones, std::string &skip_reason) {
    if (decode_tx_state_get_tx_active()) {
        skip_reason = "TX already active";
        return TxStart::Skipped;
    }
    if (amp_band_prime_busy()) {
        skip_reason = "amplifier band prime running";
        return TxStart::Skipped;
    }
    if (swr_sweep_busy()) {
        // An SWR sweep has the radio (docs/architecture/radio.md, The SWR sweep). It refuses to start over a queued QSO or
        // CQ, but the operator can queue one after; that slot is skipped.
        skip_reason = "SWR sweep running";
        return TxStart::Skipped;
    }
    if (s_swr_trip.stopped) {
        // Two transmissions in a row were stopped by the radio's lock; it stays set until the
        // operator calls CQ, replies or presses Tune (tx_scheduler_swr_operator_start()).
        skip_reason = s_stopped_reason;
        return TxStart::Skipped;
    }
    if (!porta_p4_station_call_ok()) {
        // The last guard: an entry queued before the call was cleared back to a placeholder
        // (tx_ready.h). It stays armed and goes out once a real call is set.
        skip_reason = "no callsign set";
        return TxStart::Skipped;
    }
    if (!rtc_is_set()) {
        // Until a browser sets the clock the slot phase is uptime's (docs/architecture/time.md),
        // so a transmission would land in no one's period. The entry stays armed and goes out
        // in its next slot once the clock is set.
        skip_reason = "clock not set";
        return TxStart::Skipped;
    }
    if (!s_pending_tx_valid || s_pending_tx.text.empty()) {
        skip_reason = "no pending TX";
        return TxStart::Skipped;
    }
    if (const char *rx_only = porta_p4_station_rx_only_refusal(s_pending_tx.channel.dial_hz)) {
        // The last guard: an entry queued before its band was made receive only. channel_gone_tick() ends it.
        skip_reason = rx_only;
        return TxStart::Skipped;
    }

    const int64_t now_ms = rtc_now_ms();
    const ProtocolConfig *proto = proto_of(s_pending_tx.channel.mode);
    const int slot_period = proto->slot_time_ms;
    s_tx_slot_idx = now_ms / slot_period;

    ESP_LOGI(TAG, "tx_start: TX=%s offset=%d skip=%d slot=%lld", s_pending_tx.text.c_str(),
             s_pending_tx.offset_hz, skip_tones, (long long)s_tx_slot_idx);

    ftx_message_t msg;
    const ftx_message_rc_t rc =
        ftx_message_encode(&msg, &hash_if, s_pending_tx.text.c_str());
    if (rc != FTX_MESSAGE_RC_OK) {
        ESP_LOGE(TAG, "Encode failed for TX");
        autoseq_on_tx_starting();
        return TxStart::EncodeFailed;
    }
    if (proto->protocol_id == FTX_PROTOCOL_FT4) {
        ft4_encode(msg.payload, s_tx_tones);
    } else {
        ft8_encode(msg.payload, s_tx_tones);
    }

    // FT4 beside FT8 goes out at FT8's dial plus FT4's offset plus its audio offset as a far TA tone, or, below
    // the dial (40 m), from FT4's own dial by a retune (tx_timing.h, tx_plan()).
    const float tones_span_hz = proto->tone_spacing * (proto->protocol_id == FTX_PROTOCOL_FT4 ? 3 : 7);
    // A channel on another band the radio listens to (an HL2's second receiver) is no tone's reach away, so it
    // goes out on its own dial the same way, and the radio puts its low-pass in line (hl2.md, Safety, 12).
    const int rx_dial_hz = porta_p4_station_freq_hz();
    const TxPlan plan = tx_plan(s_pending_tx.offset_hz,
                                station_tx_dial_offset_hz(s_pending_tx.channel, (uint32_t)rx_dial_hz), tones_span_hz);
    const int tx_base_hz = plan.base_hz;
    if (!tx_tones_in_range(tx_base_hz, tx_base_hz + tones_span_hz)) {
        // A wild offset: never keyed. Not counted, so the entry waits to be cancelled rather than spending tries.
        skip_reason = "TX tone " + std::to_string(tx_base_hz) + " Hz out of range";
        return TxStart::Skipped;
    }
    const int tone_idx =
        (skip_tones >= proto->total_symbols) ? proto->total_symbols : skip_tones;

    // Key the radio before autoseq is told: autoseq_on_tx_starting() records the
    // entry as transmitting and logs a QSO on RR73 or 73, so it must not run
    // for a slot that cannot go out.
    if (!radio_control_ready()) {
        skip_reason = "CAT not ready";
        return TxStart::Skipped;
    }
    const esp_err_t err = radio_control_begin_tx(rx_dial_hz + (int)plan.dial_shift_hz, tx_base_hz, rx_dial_hz);
    if (err != ESP_OK) {
        skip_reason = radio_refusal(std::string("radio TX begin failed: ") + esp_err_to_name(err));
        radio_control_end_tx();
        return TxStart::Skipped;
    }
    const int64_t keyed_ms = rtc_now_ms();  // after TX; returned, so the gap is not cut short
    const int sym_ms = (int)roundf(proto->symbol_period * 1000.0f);
    const int lead_ms = radio_control_tone_lead_ms();
    // The first tone waits the minimum TX delay after TX; however late this TX is armed (tx_timing.h). Later
    // tones are slot-anchored again.
    const int64_t slot_start_ms = (now_ms / slot_period) * slot_period;
    const int64_t first_tone_ms = std::max(tx_tone_time_ms(slot_start_ms, tone_idx, sym_ms, lead_ms),
                                           tx_first_rf_ms(keyed_ms, tx_min_delay_ms()));
    const int remaining = proto->total_symbols - tone_idx;
    const size_t n = remaining > 0 ? (size_t)remaining : 0;
    // A radio that makes the waveform itself (an HL2) takes every tone now, with when the first is due; a radio
    // keyed tone by tone (a QMX) answers ESP_ERR_NOT_SUPPORTED and tx_tick() sends each.
    const esp_err_t cpfsk = radio_control_begin_cpfsk_tx(
        static_cast<float>(tx_base_hz), n ? s_tx_tones + tone_idx : nullptr, n,
        proto->tone_spacing, proto->samples_per_symbol, proto->gaussian_bt, (int)(first_tone_ms - rtc_now_ms()),
        tx_key_to_rf());
    if (cpfsk != ESP_OK && cpfsk != ESP_ERR_NOT_SUPPORTED) {
        skip_reason = radio_refusal(std::string("CPFSK start failed: ") + esp_err_to_name(cpfsk));
        radio_control_end_tx();
        return TxStart::Skipped;
    }

    autoseq_on_tx_starting(s_pending_tx.offset_hz);

    s_tx_base_hz = tx_base_hz;
    s_tx_slot_start_ms = slot_start_ms;
    s_prev_tx_start_ms = s_this_tx_start_ms;
    s_this_tx_start_ms = now_ms;
    s_tx_tone_idx = tone_idx;
    s_tx_proto = proto;
    s_tx_lead_ms = lead_ms;
    s_tx_next_tone_time = first_tone_ms;
    s_tx_last_ta_int = -1;
    s_tx_last_ta_frac = -1;
    s_tx_keyed_down = false;

    if (skip_tones > 0) {
        ESP_LOGI(TAG, "Skipping first %d tones (late start)", skip_tones);
    }
    // No TA here: TX; keyed PTT with no RF, and the first tx_tick() TA starts
    // the RF s_tx_lead_ms after the slot boundary.

    decode_tx_state_set_tx_active(true);
    porta_p4_amp_rf_on(s_pending_tx.channel.dial_hz);
    // Deaf by overlap: the slot this transmission begins in, on each channel whose slots are as long as its
    // own or longer, which for one that ends before that channel's decode starts would otherwise be decoded
    // (ft8_tx_slot.h).
    int periods_ms[RX_MAX_CHANNELS];
    const int n_channels = rx_plan_periods_ms(periods_ms, RX_MAX_CHANNELS);
    ft8_tx_slot_transmit(s_tx_slot_idx * proto->slot_time_ms, proto->slot_time_ms, periods_ms, n_channels);
    return TxStart::Started;
}

static bool swr_lock_known(void) {
    return s_sr_probe == SrProbe::Yes;
}

// True when the latest SR reply says the lock is set.
static bool swr_lock_set(void) {
    const radio_swr_lock_t *lock = radio_control_swr_lock();
    bool locked = false;
    return swr_lock_known() && lock && lock->reply(&locked) && locked;
}

static void swr_lock_clear(const char *why) {
    const radio_swr_lock_t *lock = radio_control_swr_lock();
    if (!lock) {
        return;
    }
    const esp_err_t err = lock->clear();
    s_sr_readback_pending = err == ESP_OK;
    ESP_LOGI(TAG, "SWR protection lock cleared (%s): %s", why, esp_err_to_name(err));
}

// The operator called CQ, replied or pressed Tune (Tune: clear_anyway, since a Tune trip leaves
// the lock set). Out of the stopped state, and the lock cleared when it was set.
void tx_scheduler_swr_operator_start(bool clear_anyway) {
    if (decode_tx_state_get_tx_active()) {
        return;
    }
    // A radio with a latch of its own (an HL2's standing-wave latch, or its forward latch): the operator's tap is
    // its reset.
    radio_control_clear_tx_latch();
    if (!swr_lock_known()) {
        // No lock of the radio's to clear, but our own stop still ends with the operator's tap.
        swr_trip_operator_start(s_swr_trip);
        return;
    }
    if (amp_band_prime_busy()) {
        s_swr_operator_start_pending = true;
        s_swr_operator_clear_anyway = s_swr_operator_clear_anyway || clear_anyway;
        return;
    }
    if (swr_trip_operator_start(s_swr_trip) || clear_anyway) {
        swr_lock_clear("operator start");
    }
}

const char *tx_scheduler_swr_hold_refusal(void) {
    if (!swr_trip_start_held(s_swr_trip, esp_timer_get_time() / 1000)) {
        return nullptr;
    }
    static char s_why[96];
    snprintf(s_why, sizeof s_why, "Just stopped (%s): check the antenna, then try again", s_stopped_reason);
    return s_why;
}

bool tx_scheduler_swr_tripped(void) {
    return swr_lock_set();
}

static void abort_note(const char *reason) {
    const int64_t now_ms = rtc_now_ms();
    s_abort_until_ms = (now_ms / s_tx_proto->slot_time_ms + 1) * s_tx_proto->slot_time_ms;
    s_abort_reason = reason;
}

void tx_scheduler_swr_abort_note(void) {
    abort_note(kSwrReason);
}

const char *tx_scheduler_hud_not_keyed_reason(void) {
    return rtc_now_ms() < s_not_keyed_until_ms
               ? s_not_keyed_reason.c_str()
               : nullptr;
}

const char *tx_scheduler_hud_abort_reason(void) {
    return rtc_now_ms() < s_abort_until_ms
               ? s_abort_reason
               : nullptr;
}

// Ends every QSO and the CQ, as a second SWR trip in a row does: parked, so a late answer still finds its
// metadata, and nothing keys again until the operator starts something.
static void stop_station(void) {
    s_qso_xmit = false;
    std::vector<QsoContext> active;
    autoseq_get_active_contexts(active);
    for (const QsoContext &q : active) {
        autoseq_drop_by_entry_id(q.entry_id);
    }
}

// The armed transmission into the heard ring as it ends, or as its slot passes unkeyed: what every page shows as
// a sent line, whoever opens it (docs/architecture/decode.md, The heard ring). Its slot in its mode's slots.
static void heard_note_tx(int64_t slot_idx, const ProtocolConfig *proto, uint8_t outcome) {
    if (!s_pending_tx_valid || s_pending_tx.text.empty()) {
        return;
    }
    decode_pipeline_heard_tx(s_pending_tx.text.c_str(), slot_idx,
                             (uint8_t)(proto->slot_time_ms / 100), s_pending_tx.channel.dial_hz,
                             s_pending_tx.offset_hz, outcome);
}

// The radio's lock ended this transmission. Handled like a TX cancel (docs/architecture/autoseq.md,
// The slot cycle): not counted, no try charged, the entry re-armed for its next slot, which the
// trigger skips this one. A second trip in a row leaves the lock set and stops the station.
static void tx_swr_tripped(void) {
    heard_note_tx(s_tx_slot_idx, s_tx_proto, kHeardTxStopped);
    radio_control_end_tx();
    autoseq_on_tx_cancelled();
    decode_tx_state_set_tx_active(false);
    s_pending_tx_valid = false;
    s_tx_cancel_requested = false;
    s_tx_keyed_down = false;
    decode_tx_state_set_was_txing(false);
    s_tx_cancel_until_ms = s_tx_slot_start_ms + s_tx_proto->slot_time_ms;
    s_abort_until_ms = s_tx_cancel_until_ms;
    s_abort_reason = kSwrReason;
    s_stopped_reason = kSwrReason;

    if (swr_trip_on_trip(s_swr_trip) == SwrTripAction::Retry) {
        // What the trip happened after, so a trip with no band change behind it can be told apart (radio.md, Prime an
        // RF-sensing amplifier on a band change).
        ESP_LOGW(TAG, "TX tripped the radio's SWR protection at tone %d: lock cleared, entry re-armed "
                 "(%.1f MHz, amp primed band %d, %lld s after the previous TX)",
                 s_tx_tone_idx, porta_p4_station_freq_hz() / 1e6, porta_p4_amp_primed_band(),
                 s_prev_tx_start_ms ? (long long)((s_this_tx_start_ms - s_prev_tx_start_ms) / 1000) : -1LL);
        debug_log_line("TX slot " + std::to_string((long long)s_tx_slot_idx) +
                       " tripped SWR protection: lock cleared, not counted");
        swr_lock_clear("trip");
        return;
    }
    ESP_LOGE(TAG, "TX tripped the radio's SWR protection twice in a row: lock left set, station stopped");
    debug_log_line("TX tripped SWR protection twice in a row: stopped, CQ ended and QSOs cancelled");
    swr_trip_note_stopped(s_swr_trip, esp_timer_get_time() / 1000);
    stop_station();
}

// The radio ended this transmission by itself (an HL2: docs/architecture/hl2.md, Safety). As a trip of the QMX's
// lock, it is not counted and no try is charged. What it latched on (its standing-wave latch, its forward latch) stops the station at
// once, with nothing tried again until the operator starts something; anything else (a hot board, samples that
// fell behind) re-arms the entry for its next slot, and a second in a row stops the station.
static void tx_radio_stopped(const radio_tx_status_t &status) {
    const char *reason = status.reason ? status.reason : "radio stopped TX";
    heard_note_tx(s_tx_slot_idx, s_tx_proto, kHeardTxStopped);
    radio_control_end_tx();
    autoseq_on_tx_cancelled();
    decode_tx_state_set_tx_active(false);
    s_pending_tx_valid = false;
    s_tx_cancel_requested = false;
    s_tx_keyed_down = false;
    decode_tx_state_set_was_txing(false);
    s_tx_cancel_until_ms = s_tx_slot_start_ms + s_tx_proto->slot_time_ms;
    s_abort_until_ms = s_tx_cancel_until_ms;
    s_abort_reason = reason;
    s_stopped_reason = reason;

    if (status.latched) {
        swr_trip_on_locked_before_tx(s_swr_trip);
    } else if (swr_trip_on_trip(s_swr_trip) == SwrTripAction::Retry) {
        ESP_LOGW(TAG, "the radio stopped the transmission at tone %d (%s): entry re-armed", s_tx_tone_idx, reason);
        debug_log_line("TX slot " + std::to_string((long long)s_tx_slot_idx) + " stopped by the radio (" + reason +
                       "): not counted");
        return;
    }
    ESP_LOGE(TAG, "the radio stopped the transmission at tone %d (%s): station stopped", s_tx_tone_idx, reason);
    debug_log_line(std::string("TX stopped by the radio (") + reason + "): stopped, CQ ended and QSOs cancelled");
    swr_trip_note_stopped(s_swr_trip, esp_timer_get_time() / 1000);
    stop_station();
}

// The TX watchdog (docs/architecture/radio.md, The TX watchdog; the policy is tx_watchdog.h). However the radio
// came to be keyed and whatever our own state says, a key held past its cap is stopped through the one stop
// control. A message held that long means nothing would key it down, so the station stops too; Tune just ends.
static void tx_watchdog_tick(void) {
    int64_t since_ms = 0;
    const radio_keyed_t keyed = radio_control_keyed(&since_ms);
    if (keyed == RADIO_KEYED_NONE) {
        return;
    }
    const TxWatchdogKey key = keyed == RADIO_KEYED_TUNE ? TxWatchdogKey::Tune : TxWatchdogKey::Message;
    const int64_t now_ms = esp_timer_get_time() / 1000;
    if (!tx_watchdog_key_over(key, since_ms, now_ms)) {
        return;
    }
    const int64_t held_ms = now_ms - since_ms;
    const char *what = key == TxWatchdogKey::Tune ? "Tune" : "a transmission";
    ESP_LOGE(TAG, "TX watchdog: %s held the radio keyed %lld ms, over its %lld ms cap: stopped", what,
             (long long)held_ms, (long long)tx_watchdog_cap_ms(key));
    debug_log_line(std::string("TX watchdog: ") + what + " keyed " + std::to_string((long long)(held_ms / 1000)) +
                   " s, stopped" + (key == TxWatchdogKey::Message ? ", CQ ended and QSOs cancelled" : ""));
    if (key == TxWatchdogKey::Message) {
        stop_station();
    }
    porta_host_tx_cancel();  // tx_scheduler_cancel(), Tune, a prime and a sweep
    // The stop above reaches the radio only while CAT is ready; this one also ends the key's timing, so a radio
    // that went away keyed is not stopped again every pass.
    radio_control_end_tx();
    abort_note(kWatchdogReason);
}

// Learns at each CAT connect whether the radio answers SR; (QMX 1_04_004 and later), and
// whether it was already locked. Waits out a transmission, which clears the replies.
static void swr_lock_tick(void) {
    if (!radio_control_ready()) {
        s_sr_was_ready = false;
        s_sr_probe = SrProbe::Idle;
        s_sr_readback_pending = false;
        s_swr_operator_start_pending = false;
        s_swr_operator_clear_anyway = false;
        return;
    }
    const radio_swr_lock_t *lock = radio_control_swr_lock();
    if (!lock) {
        return;
    }
    if (!s_sr_was_ready) {
        s_sr_was_ready = true;
        s_sr_probe = SrProbe::Idle;
        s_sr_probe_tries = 0;
        // A new connection starts clean, whichever way the probe goes: a radio switched off and on has
        // no lock set, and a stop left standing here could not be cleared by anything (2026-11-14).
        s_swr_trip = SwrTrip{};
        lock->poll_with_meters(false);
    }
    if (!porta_p4_station_amp_swr_guard()) {
        // Off (the default): no probe, no SR; in the poll, trips go unseen as before.
        if (s_sr_probe != SrProbe::Idle) {
            lock->poll_with_meters(false);
            s_swr_trip = SwrTrip{};
            s_sr_readback_pending = false;
            s_sr_probe = SrProbe::Idle;
        }
        s_swr_operator_start_pending = false;
        s_swr_operator_clear_anyway = false;
        return;
    }
    if (decode_tx_state_get_tx_active() || amp_band_prime_busy() || swr_sweep_busy()) {
        if (s_sr_probe == SrProbe::Waiting) {
            s_sr_probe = SrProbe::Idle;
        }
        return;
    }
    if (s_swr_operator_start_pending) {
        const bool clear_anyway = s_swr_operator_clear_anyway;
        s_swr_operator_start_pending = false;
        s_swr_operator_clear_anyway = false;
        if (swr_trip_operator_start(s_swr_trip) || clear_anyway) {
            swr_lock_clear("deferred operator start");
        }
        return;
    }
    const int64_t now_ms = rtc_now_ms();
    bool locked = false;
    switch (s_sr_probe) {
    case SrProbe::Idle:
        if (lock->query() == ESP_OK) {
            s_sr_probe = SrProbe::Waiting;
            s_sr_probe_deadline_ms = now_ms + kSrProbeMs;
        }
        break;
    case SrProbe::Waiting:
        if (lock->reply(&locked)) {
            s_sr_probe = SrProbe::Yes;
            lock->poll_with_meters(true);
            ESP_LOGI(TAG, "SR; answered: SWR protection lock is %s", locked ? "SET" : "clear");
            s_swr_trip = SwrTrip{};  // a new connection starts clean
            if (locked) {
                s_stopped_reason = kSwrReason;  // not what another radio last stopped on
                swr_trip_on_locked_before_tx(s_swr_trip);
                debug_log_line("SWR protection lock set before we keyed: stopped until CQ, reply or Tune");
            }
        } else if (now_ms >= s_sr_probe_deadline_ms) {
            if (++s_sr_probe_tries < kSrProbeTries) {
                ESP_LOGI(TAG, "SR; unanswered, asking again (%d of %d)", s_sr_probe_tries + 1, kSrProbeTries);
                s_sr_probe = SrProbe::Idle;
                break;
            }
            s_sr_probe = SrProbe::No;
            ESP_LOGW(TAG, "SR; unanswered: SWR protection is not handled on this connection "
                          "(QMX firmware before 1_04_004?)");
            debug_log_line("SR; unanswered: SWR protection not handled (QMX firmware before 1_04_004?)");
        }
        break;
    case SrProbe::Yes:
        if (s_sr_readback_pending && lock->reply(&locked)) {
            s_sr_readback_pending = false;
            if (locked) {
                ESP_LOGW(TAG, "SR0; did not clear the SWR protection lock");
                debug_log_line("SR0; did not clear the SWR protection lock");
            }
        }
        break;
    case SrProbe::No:
        break;
    }
}

static void tx_tick(void) {
    if (!decode_tx_state_get_tx_active()) {
        return;
    }

    const int64_t now_ms = rtc_now_ms();

    if (s_tx_cancel_requested) {
        ESP_LOGI(TAG, "tx_tick: TX cancelled at tone %d", s_tx_tone_idx);
        heard_note_tx(s_tx_slot_idx, s_tx_proto, kHeardTxStopped);
        radio_control_end_tx();
        autoseq_on_tx_cancelled();
        decode_tx_state_set_tx_active(false);
        s_pending_tx_valid = false;
        s_tx_cancel_requested = false;
        s_tx_keyed_down = false;
        decode_tx_state_set_was_txing(false);
        return;
    }

    if (swr_lock_set()) {
        tx_swr_tripped();
        return;
    }
    radio_tx_status_t status = {};
    if (radio_control_tx_status(&status) && status.stopped) {
        tx_radio_stopped(status);
        return;
    }

    if (now_ms < s_tx_next_tone_time) {
        return;
    }

    if (!s_tx_keyed_down && s_tx_tone_idx >= s_tx_proto->total_symbols) {
        // The last tone has run its symbol. Key down, then release PTT after
        // the tail, so an amplifier on the radio's PTT sees no RF at release.
        // A radio with no key-up goes straight to RX;.
        s_tx_keyed_down = true;
        s_tx_rx_at_ms = now_ms + (radio_control_key_up() == ESP_OK ? kTxKeyUpTailMs : 0);
    }
    if (s_tx_keyed_down) {
        if (now_ms < s_tx_rx_at_ms) {
            return;
        }
        ESP_LOGI(TAG, "tx_tick: TX complete, all %d tones sent", s_tx_proto->total_symbols);
        heard_note_tx(s_tx_slot_idx, s_tx_proto, 0);
        radio_control_end_tx();
        autoseq_mark_sent(s_tx_slot_idx);
        swr_trip_on_clean(s_swr_trip);
        decode_tx_state_set_tx_active(false);
        s_pending_tx_valid = false;
        s_tx_cancel_requested = false;
        s_tx_keyed_down = false;
        return;
    }

    const float tone_hz = s_tx_base_hz + s_tx_proto->tone_spacing * s_tx_tones[s_tx_tone_idx];
    tx_send_ta(tone_hz);
    s_tx_tone_idx++;
    s_tx_next_tone_time =
        tx_tone_time_ms(s_tx_slot_start_ms, s_tx_tone_idx,
                        (int)roundf(s_tx_proto->symbol_period * 1000.0f), s_tx_lead_ms);
}

static void check_slot_boundary(void) {
    const int64_t now_ms = rtc_now_ms();
    // The armed entry's own slots: FT4's 7.5 s periods for an FT4 one, FT8's otherwise.
    const ProtocolConfig *proto = (s_qso_xmit && s_pending_tx_valid) ? proto_of(s_pending_tx.channel.mode) : &kProtocolFT8;
    const int slot_period = proto->slot_time_ms;
    const int64_t slot_idx = now_ms / slot_period;
    const int slot_ms = (int)(now_ms % slot_period);
    const int slot_parity = (int)(slot_idx & 1);

    if (slot_parity != s_last_slot_parity) {
        s_last_slot_parity = slot_parity;
    }

    if (decode_tx_state_get_was_txing() && !decode_tx_state_get_tx_active()) {
        ESP_LOGI(TAG, "TX completed, calling tick (slot %lld, parity %d)", (long long)slot_idx,
                 slot_parity);
        autoseq_tick(slot_idx, slot_parity, 0);
        decode_tx_state_set_was_txing(false);
    }

    if (!decode_tx_state_get_was_txing() && !decode_tx_state_get_tx_active() &&
        !(s_qso_xmit && s_pending_tx_valid)) {
        tx_scheduler_arm_from_autoseq();
    }

    // The armed TX must still be autoseq's head. A queue change that did not
    // re-arm -- a Port A QUEUE_CANCEL landing between the decode and this slot
    // -- would otherwise key the cancelled message once. Same entry but
    // changed text (a live change of modifier) is refreshed in place rather than
    // re-armed, so a switch made after this slot armed still lands in it.
    if (s_qso_xmit && s_pending_tx_valid && !decode_tx_state_get_tx_active() &&
        autoseq_head_changed_or_refresh(&s_pending_tx)) {
        s_qso_xmit = false;
        s_pending_tx_valid = false;
        tx_scheduler_arm_from_autoseq();
    }

    // The armed entry's band primed as soon as the slot's quiet end allows, so it goes out on time.
    if (s_qso_xmit && s_pending_tx_valid && !decode_tx_state_get_tx_active() && !amp_band_prime_busy() &&
        radio_control_tx_settled()) {
        porta_p4_amp_prime_ahead(s_pending_tx.channel.dial_hz, (int)(now_ms % AMP_BAND_PRIME_SLOT_MS));
    }

    // The previous slot's decode is applied once the decode task has marked it
    // and this loop has taken its result (decode_pipeline_apply()). Read in this
    // order: the decode task publishes before it marks (decode_pipeline.cpp).
    // A transmission is gated by its own channel's previous slot, in that channel's units: FT4's by its
    // previous period. An entry on no channel of the plan (-1) is never keyed: we transmit where we listen.
    // The station's own decode in progress holds only a transmission on the station's channel:
    // a reply on another channel has its decode first (ft8_audio_pipeline.h, reply_channel) and the station's
    // after it, past the boundary when the channels share a budget, and would key seconds late waiting for it
    // (bench, 2026-12-17: 18 tones late on 20 m beside 40 m).
    const int gate_channel = (s_qso_xmit && s_pending_tx_valid) ? rx_plan_channel_of(s_pending_tx.channel) : -1;
    const int64_t applied = decode_tx_state_get_applied_idx(gate_channel);
    if (s_qso_xmit && s_target_slot_parity == slot_parity && now_ms >= s_tx_cancel_until_ms &&
        now_ms >= s_tx_skip_until_ms &&
        slot_ms < (slot_period * 4 / 15) && !decode_tx_state_get_tx_active() &&
        !amp_band_prime_busy() && radio_control_tx_settled() &&
        !(gate_channel == rx_plan_station_channel() && decode_tx_state_get_decode_in_progress()) &&
        applied >= slot_idx - 1 &&
        !decode_pipeline_result_pending(gate_channel)) {

        // An amplifier on another band that the slot's quiet end did not prime (the entry came too late for it,
        // or the band was set at boot) primes now; this TX waits out the pulse and starts late in the same slot
        // (docs/architecture/radio.md, Prime an RF-sensing amplifier on a band change).
        if (porta_p4_amp_prime_before_tx(s_pending_tx.channel.dial_hz)) {
            return;
        }
        ESP_LOGI(TAG, "TX trigger: starting TX in slot %lld (parity %d)", (long long)slot_idx,
                 slot_parity);

        const int sym_ms = (int)roundf(proto->symbol_period * 1000.0f);
        // A radio handed the whole waveform cannot start inside a symbol, so a late start is its next whole tone.
        const int skip_tones =
            radio_takes_waveform()
                ? tx_skip_tones_whole(slot_ms, sym_ms, radio_control_tone_lead_ms(), tx_min_delay_ms())
                : tx_skip_tones(slot_ms, sym_ms, radio_control_tone_lead_ms(), tx_min_delay_ms());
        if (skip_tones < proto->total_symbols) {
            if (s_pending_tx_valid && !s_pending_tx.text.empty()) {
                std::string skip_reason;
                const TxStart started = tx_start(skip_tones, skip_reason);
                if (started == TxStart::Skipped) {
                    // Armed still, so the entry goes out in its next slot; the
                    // guard stops another attempt in this one.
                    s_tx_skip_until_ms = (slot_idx + 1) * slot_period;
                    s_not_keyed_until_ms = s_tx_skip_until_ms;
                    s_not_keyed_reason = skip_reason;
                    heard_note_tx(slot_idx, proto, kHeardTxNotKeyed);
                    ESP_LOGW(TAG, "TX slot %lld skipped, not counted: %s", (long long)slot_idx,
                             skip_reason.c_str());
                    debug_log_line("TX slot " + std::to_string((long long)slot_idx) +
                                   " skipped, not counted: " + skip_reason);
                } else {
                    s_qso_xmit = false;
                    decode_tx_state_set_was_txing(true);
                    if (started == TxStart::Started) {
                        log_rxtx_line('T', 0, s_pending_tx.offset_hz, s_pending_tx.text,
                                      s_pending_tx.repeat_counter);
                    }
                }
            }
        }
    }
}

// The radio went away (CAT lost, or another radio selected): what was queued ends, as on a second SWR trip in a
// row, so nothing keys by itself when a radio is back, however much later (docs/architecture/autoseq.md, The
// queue). Call CQ and a reply are refused meanwhile (tx_ready.h), so nothing is queued until the operator acts.
static void radio_lost_tick(void) {
    static bool s_was_ready = false;
    const bool ready = radio_control_ready();
    if (s_was_ready && !ready) {
        std::vector<QsoContext> active;
        autoseq_get_active_contexts(active);
        if (!active.empty()) {
            // The CQ is a queue entry too (CALLING), so it is said apart from the QSOs.
            bool cq = false;
            int qsos = 0;
            for (const QsoContext& c : active) {
                if (c.state == AutoseqState::CALLING) {
                    cq = true;
                } else {
                    qsos++;
                }
            }
            char line[64];
            snprintf(line, sizeof line, "Radio lost: %s%d queued QSO(s) cancelled", cq ? "CQ ended, " : "", qsos);
            ESP_LOGW(TAG, "%s", line);
            debug_log_line(line);
        }
        stop_station();
        s_pending_tx_valid = false;
    }
    s_was_ready = ready;
}

// An entry on a channel the station no longer listens to has nothing to go out on (docs/architecture/autoseq.md,
// The queue): the radio's dial was moved by hand or refused, or FT4 stopped being decoded. It ends as the row's
// x ends it: the CQ removed, a QSO parked, so its station's next decode revives it once the channel is back.
// So does an entry on a band the operator has since made receive only (station.h, rx_only_bands).
// Not while the station itself moves the dial (a transmission, an amplifier prime, an SWR sweep), and only once
// it has held for kChannelGoneMs, so the moment between setting a dial and the radio reporting it ends nothing.
static constexpr int64_t kChannelGoneMs = 2000;

static void channel_gone_tick(void) {
    static int64_t s_gone_since_ms = 0;
    if (!radio_control_ready() || decode_tx_state_get_tx_active() || amp_band_prime_busy() || swr_sweep_busy()) {
        s_gone_since_ms = 0;
        return;
    }
    // Every main-loop pass: the non-allocating accessors, and the ids gone collected before any is dropped.
    const StationDials dials = porta_p4_station_dials();
    uint16_t gone[AUTOSEQ_MAX_QUEUE];
    int n_gone = 0;
    bool cq = false;
    int qsos = 0;
    char rx_only[32] = "";  // the refusal of an entry on a band made receive only, if any is
    const int n = autoseq_active_count();
    for (int i = 0; i < n && n_gone < AUTOSEQ_MAX_QUEUE; ++i) {
        QsoContext c;
        if (!autoseq_get_active_context(i, &c)) continue;
        const char *this_rx_only = porta_p4_station_rx_only_refusal(c.channel.dial_hz);
        if (this_rx_only) {
            snprintf(rx_only, sizeof rx_only, "%s", this_rx_only);
        } else if (station_on_dial(dials) && rx_plan_channel_of(c.channel) >= 0) {
            continue;
        }
        gone[n_gone++] = c.entry_id;
        if (c.state == AutoseqState::CALLING) {
            cq = true;
        } else {
            qsos++;
        }
    }
    const int64_t now_ms = esp_timer_get_time() / 1000;
    if (n_gone == 0) {
        s_gone_since_ms = 0;
        return;
    }
    if (s_gone_since_ms == 0) {
        s_gone_since_ms = now_ms;
    }
    if (now_ms - s_gone_since_ms < kChannelGoneMs) {
        return;
    }
    s_gone_since_ms = 0;
    for (int i = 0; i < n_gone; ++i) {
        autoseq_drop_by_entry_id(gone[i]);
    }
    char why[40];
    const char *off = station_off_dial_refusal(dials, why, sizeof why);
    char line[96];
    snprintf(line, sizeof line, "%s: %s%d queued QSO(s) parked", off ? off : rx_only[0] ? rx_only : "Channel no longer listened to",
             cq ? "CQ ended, " : "", qsos);
    ESP_LOGW(TAG, "%s", line);
    debug_log_line(line);
    tx_scheduler_rearm();
}

void tx_scheduler_tick(void) {
    tx_watchdog_tick();
    radio_lost_tick();
    channel_gone_tick();
    swr_lock_tick();
    check_slot_boundary();
    tx_tick();
}

bool tx_scheduler_hud_active(void) {
    return decode_tx_state_get_tx_active();
}

RxMode tx_scheduler_armed_mode(void) {
    return s_pending_tx_valid ? s_pending_tx.channel.mode : RxMode::FT8;
}

bool tx_scheduler_hud_snapshot(const char **text_out, int *offset_hz_out, RxChannel *channel_out) {
    if (!s_pending_tx_valid || s_pending_tx.text.empty()) {
        return false;
    }
    if (text_out) {
        *text_out = s_pending_tx.text.c_str();
    }
    if (offset_hz_out) {
        *offset_hz_out = s_pending_tx.offset_hz;
    }
    if (channel_out) {
        *channel_out = s_pending_tx.channel;
    }
    return true;
}
