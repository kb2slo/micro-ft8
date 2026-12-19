// hl2_tx.cpp — one transmission on an HL2, packet by packet (hl2_tx.h).

#include <cmath>
#include <cstring>

#include "hl2_tx.h"

namespace {

constexpr int kSampleRate = 48000;
constexpr int64_t kUsPerMs = 1000;

uint32_t samples_in(int64_t us)
{
    return us <= 0 ? 0u : static_cast<uint32_t>((us * kSampleRate + 500000) / 1000000);
}

// The two power codes, the larger first: which word is forward depends on the unit's wiring (hl2_swr()).
void forward_reverse(const Hl2Telemetry& t, uint16_t* forward, uint16_t* reverse)
{
    const bool as_named = t.forward_code >= t.reverse_code;
    *forward = as_named ? t.forward_code : t.reverse_code;
    *reverse = as_named ? t.reverse_code : t.forward_code;
}

// Why the HL2 may not transmit at all just now, from what it reports of itself.
Hl2TxFault radio_refuses(const Hl2Telemetry& t)
{
    // A code of 0 is an HL2 that has never given a reading (hl2_apply_status() keeps the last), not one at -50 C.
    if (!(t.seen & 0x02) || t.temperature_code == 0 || hl2_temperature_c(t.temperature_code) > kHl2TxMaxTemperatureC) {
        return Hl2TxFault::Temperature;
    }
    if ((t.seen & 0x01) && t.tx_inhibited) {
        return Hl2TxFault::Inhibited;
    }
    return Hl2TxFault::None;
}

void end(Hl2Tx* tx, Hl2TxFault fault)
{
    tx->state = Hl2TxState::Idle;
    if (tx->report.fault == Hl2TxFault::None) {
        tx->report.fault = fault;
    }
}

// A fault found while the stream is whole: the carrier ramps down and the zeros follow, as for a cancel. One
// that comes before the first tone sample leaves nothing to ramp: only zeros follow, and no tone is ever sent.
void wind_down(Hl2Tx* tx, Hl2TxFault fault)
{
    if (tx->report.fault == Hl2TxFault::None) {
        tx->report.fault = fault;
    }
    if (tx->stopping) {
        return;
    }
    tx->stopping = true;
    tx->lead_samples = 0;
    const bool tone_sent = tx->report.tone_samples > 0;
    gfsk_tx_stop(&tx->waveform, tone_sent ? static_cast<uint32_t>(kHl2TxStopRampMs * kSampleRate / 1000) : 0u);
}

// The standing-wave latch: over the limit, with enough forward power to read it, for kHl2TxSwrTripMs on end.
bool swr_trips(Hl2Tx* tx, const Hl2Telemetry& t, int64_t now_us)
{
    uint16_t forward, reverse;
    forward_reverse(t, &forward, &reverse);
    if (hl2_power_watts(forward) < kHl2TxSwrMinForwardWatts || hl2_swr(forward, reverse) < kHl2TxSwrLimit) {
        tx->swr_over_since_us = 0;
        return false;
    }
    if (tx->swr_over_since_us == 0) {
        tx->swr_over_since_us = now_us;
    }
    return now_us - tx->swr_over_since_us >= kHl2TxSwrTripMs * kUsPerMs;
}

// The forward latch: the steady carrier's first kHl2TxNoForwardReadings averaged under what the standing-wave
// latch reads from (hl2_tx.h). The mean, so a reading or two that dropped out does not trip it; and of those
// first ones alone, so a carrier that read well then is the standing-wave latch's business from there on.
bool forward_missing(const Hl2Tx* tx)
{
    return tx->needs_forward && tx->report.power_readings == kHl2TxNoForwardReadings &&
           hl2_power_watts(tx->report.forward_code) < kHl2TxSwrMinForwardWatts;
}

// Over the temperature limit for kHl2TxTemperatureTripMs on end, while keyed (hl2_tx.h: why not one reading).
bool temperature_trips(Hl2Tx* tx, const Hl2Telemetry& t, int64_t now_us)
{
    if (hl2_temperature_c(t.temperature_code) <= kHl2TxMaxTemperatureC) {
        tx->hot_since_us = 0;
        return false;
    }
    if (tx->report.hot_packets < UINT16_MAX) {
        ++tx->report.hot_packets;
    }
    if (tx->hot_since_us == 0) {
        tx->hot_since_us = now_us;
    }
    return now_us - tx->hot_since_us >= kHl2TxTemperatureTripMs * kUsPerMs;
}

void note_telemetry(Hl2Tx* tx, const Hl2Telemetry& t, int64_t now_us)
{
    Hl2TxReport& r = tx->report;
    // Power and temperature from when the HL2 is playing: before that there is no RF to read, and what the
    // words hold just after keying is not a reading (hl2_tx.h).
    if (now_us - tx->keyed_at_us >= kHl2TxLatencyMs * kUsPerMs && (t.seen & 0x02)) {
        r.max_temperature_c = fmaxf(r.max_temperature_c, hl2_temperature_c(t.temperature_code));
    }
    if (now_us - tx->keyed_at_us >= kHl2TxLatencyMs * kUsPerMs && (t.seen & 0x01) && t.adc_clipped &&
        r.clipped_packets < UINT16_MAX) {
        ++r.clipped_packets;
    }
    // Power and PA current are means over the steady carrier: the tones are playing and have been for the settle
    // time, and more are still being handed over, so what plays now is not yet the ramp down or the tail.
    const int64_t steady_from_us = tx->first_tone_us + r.start_late_us + kHl2TxPowerSettleMs * kUsPerMs;
    if (!tx->stopping && now_us >= steady_from_us && gfsk_tx_remaining(&tx->waveform) > 0 && (t.seen & 0x06) == 0x06) {
        tx->forward_sum += t.forward_code;
        tx->reverse_sum += t.reverse_code;
        tx->current_sum += t.bias_code;
        const float n = static_cast<float>(++r.power_readings);
        const float named_forward = tx->forward_sum / n, named_reverse = tx->reverse_sum / n;
        r.power_words_swapped = named_reverse > named_forward;
        r.forward_code = r.power_words_swapped ? named_reverse : named_forward;
        r.reverse_code = r.power_words_swapped ? named_forward : named_reverse;
        r.current_code = tx->current_sum / n;
        if (tx->sweep && tx->point_skip > 0) {
            --tx->point_skip;
        } else if (tx->sweep) {
            tx->point_forward_sum += t.forward_code;
            tx->point_reverse_sum += t.reverse_code;
            ++tx->point_n;
        }
        tx->recent_forward_sum += t.forward_code;
        tx->recent_reverse_sum += t.reverse_code;
        if (++tx->recent_n == kHl2TxRecentReadings) {
            const float named_f = tx->recent_forward_sum / static_cast<float>(kHl2TxRecentReadings);
            const float named_r = tx->recent_reverse_sum / static_cast<float>(kHl2TxRecentReadings);
            tx->recent_forward = fmaxf(named_f, named_r);
            tx->recent_reverse = fminf(named_f, named_r);
            tx->recent_read = true;
            tx->recent_forward_sum = tx->recent_reverse_sum = 0;
            tx->recent_n = 0;
        }
    }
    // The FIFO's depth once it is playing: for the first latency it is only filling.
    if ((t.seen & 0x01) && now_us - tx->keyed_at_us >= (kHl2TxLatencyMs + kHl2TxFifoGraceMs) * kUsPerMs) {
        const uint16_t waiting = static_cast<uint16_t>(hl2_tx_fifo_samples(t));
        r.fifo_min = waiting < r.fifo_min ? waiting : r.fifo_min;
        r.fifo_max = waiting > r.fifo_max ? waiting : r.fifo_max;
    }
}

// The next packet's samples: what is left of the silence, then of the waveform, then of the tail.
void fill(Hl2Tx* tx, int16_t* iq)
{
    float* frames = tx->frames;
    int at = 0;
    memset(iq, 0, 2 * HL2_TX_SAMPLES_PER_PACKET * sizeof iq[0]);
    while (at < HL2_TX_SAMPLES_PER_PACKET && tx->lead_samples > 0) {
        ++at;
        --tx->lead_samples;
    }
    const int made = gfsk_tx_read(&tx->waveform, frames, HL2_TX_SAMPLES_PER_PACKET - at);
    const float scale = tx->amplitude * 32767.0f;
    for (int k = 0; k < made; ++k) {
        iq[2 * (at + k)] = static_cast<int16_t>(lrintf(frames[2 * k] * scale));
        iq[2 * (at + k) + 1] = static_cast<int16_t>(lrintf(frames[2 * k + 1] * (kHl2TxNegateQ ? -scale : scale)));
    }
    at += made;
    tx->report.tone_samples += static_cast<uint32_t>(made);
    while (at < HL2_TX_SAMPLES_PER_PACKET && tx->tail_samples > 0) {
        ++at;
        --tx->tail_samples;
    }
}

}  // namespace

const char* hl2_tx_fault_name(Hl2TxFault fault)
{
    switch (fault) {
        case Hl2TxFault::None:
            return "none";
        case Hl2TxFault::Busy:
            return "already transmitting";
        case Hl2TxFault::Signal:
            return "signal outside what the HL2 can be sent";
        case Hl2TxFault::SwrLatched:
            return "SWR protection is latched";
        case Hl2TxFault::Swr:
            return "high SWR";
        case Hl2TxFault::NoForward:
            return "no forward power read";
        case Hl2TxFault::Temperature:
            return "the HL2 is too hot, or has not reported its temperature";
        case Hl2TxFault::Inhibited:
            return "the HL2's TX inhibit input is on";
        case Hl2TxFault::Filter:
            return "its low-pass was not in line in time";
        case Hl2TxFault::Gap:
            return "transmit samples fell behind";
        case Hl2TxFault::FifoDry:
            return "the HL2's transmit buffer ran dry";
        case Hl2TxFault::Stream:
            return "the HL2's stream stopped";
    }
    return "unknown";
}

void hl2_tx_init(Hl2Tx* tx)
{
    memset(tx, 0, sizeof *tx);
    tx->state = Hl2TxState::Idle;
}

Hl2TxFault hl2_tx_begin(Hl2Tx* tx, const Hl2TxRequest& request, const Hl2Telemetry& telemetry, int64_t now_us)
{
    if (tx->state != Hl2TxState::Idle) {
        return Hl2TxFault::Busy;
    }
    if (tx->swr_latched) {
        return Hl2TxFault::SwrLatched;
    }
    if (tx->forward_latched) {
        return Hl2TxFault::NoForward;
    }
    const Hl2TxFault refused = radio_refuses(telemetry);
    if (refused != Hl2TxFault::None) {
        return refused;
    }
    if (!(request.amplitude > 0.0f) || request.amplitude > 1.0f) {
        return Hl2TxFault::Signal;  // not clamped: a level the caller did not mean is not sent
    }
    if (request.lead_in_ms > kHl2TxMaxLeadInMs) {
        return Hl2TxFault::Signal;  // nor a key held that long ahead of nothing
    }
    if (!gfsk_tx_begin(&tx->waveform, request.symbols, request.n_symbols, request.base_hz, request.samples_per_symbol,
                       request.bt, kSampleRate)) {
        return Hl2TxFault::Signal;
    }
    tx->report = Hl2TxReport{};
    tx->report.fifo_min = UINT16_MAX;
    tx->amplitude = request.amplitude;
    tx->lead_in_us = (request.lead_in_ms > kHl2TxLeadInMs ? request.lead_in_ms : kHl2TxLeadInMs) * kUsPerMs;
    tx->sweep = request.sweep;
    tx->needs_forward = !request.sweep && request.milliwatts >= kHl2TxForwardFromMilliwatts;
    tx->first_tone_us = request.first_tone_us;
    tx->keyed_at_us = 0;
    tx->last_packet_us = now_us;
    tx->swr_over_since_us = 0;
    tx->hot_since_us = 0;
    tx->forward_sum = tx->reverse_sum = tx->current_sum = 0;
    tx->recent_forward_sum = tx->recent_reverse_sum = 0;
    tx->recent_n = 0;
    tx->recent_read = false;
    tx->sweep_point_us = request.first_tone_us > now_us ? request.first_tone_us : now_us;  // held from its first tone
    tx->point_skip = kHl2TxSweepSettleReadings;
    tx->point_n = 0;
    tx->point_forward_sum = tx->point_reverse_sum = 0;
    tx->lead_samples = 0;
    tx->tail_samples = kHl2TxTailSamples;
    tx->stopping = false;
    tx->state = Hl2TxState::Armed;
    return Hl2TxFault::None;
}

bool hl2_tx_packet(Hl2Tx* tx, int64_t now_us, const Hl2Telemetry& telemetry, int16_t* iq, bool filter_in_line)
{
    switch (tx->state) {
        case Hl2TxState::Idle:
            return false;
        case Hl2TxState::Armed: {
            // A sample plays the latency after it is sent, so the first tone is sent that much early, and the keyed
            // silence before it starts the lead-in earlier still. Begun too late for all of that, it keys at once
            // and the tones start as early as they can; later than kHl2TxMaxLateMs, it never keys.
            const int64_t tone_sent_at_us = tx->first_tone_us - kHl2TxLatencyMs * kUsPerMs;
            if (now_us < tone_sent_at_us - tx->lead_in_us) {
                return false;
            }
            if (now_us > tone_sent_at_us + kHl2TxMaxLateMs * kUsPerMs) {
                tx->report.start_late_us = static_cast<int32_t>(now_us - tone_sent_at_us);
                end(tx, Hl2TxFault::Gap);
                return false;
            }
            if (!filter_in_line) {
                end(tx, Hl2TxFault::Filter);
                return false;
            }
            const Hl2TxFault refused = radio_refuses(telemetry);
            if (refused != Hl2TxFault::None) {
                end(tx, refused);
                return false;
            }
            tx->lead_samples = samples_in(tone_sent_at_us - now_us);
            tx->report.start_late_us = now_us > tone_sent_at_us ? static_cast<int32_t>(now_us - tone_sent_at_us) : 0;
            tx->report.key_to_rf_us =
                static_cast<int32_t>((now_us < tone_sent_at_us ? tone_sent_at_us - now_us : 0) + kHl2TxLatencyMs * kUsPerMs);
            tx->keyed_at_us = now_us;
            tx->last_packet_us = now_us;
            tx->state = Hl2TxState::Keyed;
            break;
        }
        case Hl2TxState::Keyed:
            break;
    }

    // Keyed. First what ends it with no further sample: the HL2 is no longer playing what it was sent in step.
    const int64_t gap_us = now_us - tx->last_packet_us;
    if (gap_us > tx->report.max_gap_us) {
        tx->report.max_gap_us = static_cast<uint32_t>(gap_us);
    }
    if (gap_us > kHl2TxGapMs * kUsPerMs) {
        end(tx, Hl2TxFault::Gap);
        return false;
    }
    const bool past_grace = now_us - tx->keyed_at_us >= kHl2TxFifoGraceMs * kUsPerMs;
    if (past_grace && (telemetry.seen & 0x01) && telemetry.tx_fifo_recovery) {
        end(tx, Hl2TxFault::FifoDry);
        return false;
    }
    tx->last_packet_us = now_us;
    note_telemetry(tx, telemetry, now_us);

    // Then what winds it down: the stream is whole, so the carrier is ramped off and tailed with zeros.
    if (!tx->stopping) {
        if (!tx->sweep && swr_trips(tx, telemetry, now_us)) {
            tx->swr_latched = true;
            wind_down(tx, Hl2TxFault::Swr);
        } else if (forward_missing(tx)) {
            tx->forward_latched = true;
            wind_down(tx, Hl2TxFault::NoForward);
        } else if (temperature_trips(tx, telemetry, now_us)) {
            wind_down(tx, Hl2TxFault::Temperature);
        } else if ((telemetry.seen & 0x01) && telemetry.tx_inhibited) {
            wind_down(tx, Hl2TxFault::Inhibited);
        } else if (tx->sweep && now_us - tx->sweep_point_us > kHl2TxSweepHoldMs * kUsPerMs) {
            hl2_tx_stop(tx);  // its sweep stopped asking
        }
    }

    if (tx->lead_samples == 0 && gfsk_tx_remaining(&tx->waveform) == 0 && tx->tail_samples == 0) {
        end(tx, Hl2TxFault::None);  // the packet before this one carried the last zeros
        return false;
    }
    fill(tx, iq);
    ++tx->report.keyed_packets;
    return true;
}

void hl2_tx_stop(Hl2Tx* tx)
{
    switch (tx->state) {
        case Hl2TxState::Idle:
            return;
        case Hl2TxState::Armed:
            tx->state = Hl2TxState::Idle;
            return;
        case Hl2TxState::Keyed:
            tx->report.stopped = tx->report.stopped || gfsk_tx_remaining(&tx->waveform) > 0;
            wind_down(tx, Hl2TxFault::None);
            return;
    }
}

void hl2_tx_stream_lost(Hl2Tx* tx)
{
    if (tx->state != Hl2TxState::Idle) {
        end(tx, Hl2TxFault::Stream);
    }
}

void hl2_tx_clear_latches(Hl2Tx* tx)
{
    tx->swr_latched = false;
    tx->forward_latched = false;
}

bool hl2_tx_power_swr(const Hl2Tx* tx, float* watts, float* swr)
{
    const float forward_code = tx->recent_read ? tx->recent_forward : tx->report.forward_code;
    const float reverse_code = tx->recent_read ? tx->recent_reverse : tx->report.reverse_code;
    const float forward_watts = hl2_power_watts(forward_code);
    if (tx->report.power_readings == 0 || forward_watts < kHl2TxSwrMinForwardWatts) {
        return false;
    }
    *watts = forward_watts;
    *swr = hl2_swr(forward_code, reverse_code);
    return true;
}

void hl2_tx_sweep_point(Hl2Tx* tx, int64_t now_us)
{
    if (!tx->sweep || tx->state == Hl2TxState::Idle) {
        return;
    }
    tx->sweep_point_us = now_us > tx->sweep_point_us ? now_us : tx->sweep_point_us;
    tx->point_skip = kHl2TxSweepSettleReadings;
    tx->point_n = 0;
    tx->point_forward_sum = tx->point_reverse_sum = 0;
}

bool hl2_tx_sweep_point_swr(const Hl2Tx* tx, float* watts, float* swr)
{
    if (!tx->sweep || tx->state != Hl2TxState::Keyed || tx->stopping || tx->point_n < kHl2TxSweepMinReadings) {
        return false;
    }
    const float a = static_cast<float>(tx->point_forward_sum) / static_cast<float>(tx->point_n);
    const float b = static_cast<float>(tx->point_reverse_sum) / static_cast<float>(tx->point_n);
    const float forward_code = fmaxf(a, b), reverse_code = fminf(a, b);
    const float forward_watts = hl2_power_watts(forward_code);
    if (forward_watts < kHl2TxSwrMinForwardWatts) {
        return false;
    }
    *watts = forward_watts;
    *swr = hl2_swr(forward_code, reverse_code);
    return true;
}

void hl2_tx_levels_init(Hl2TxLevels* levels)
{
    memset(levels, 0, sizeof *levels);
}

int hl2_tx_band(uint32_t hz)
{
    // Each edge is between two bands: 160 | 80 | 60 | 40 | 30 | 20 | 17 | 15 | 12 | 10 m.
    static const uint32_t kEdges[kHl2TxBands - 1] = {2700000,  4500000,  6200000,  8600000, 12000000,
                                                     16200000, 19600000, 23000000, 26500000};
    int band = 0;
    while (band < kHl2TxBands - 1 && hz >= kEdges[band]) {
        ++band;
    }
    return band;
}

float hl2_tx_level_amplitude(const Hl2TxLevels* levels, int band, int milliwatts)
{
    if (band < 0 || band >= kHl2TxBands || milliwatts <= 0) {
        return 0.0f;
    }
    int full = kHl2TxFullStartMilliwatts;
    for (const Hl2TxLevels::Kept& kept : levels->kept[band]) {
        if (kept.milliwatts == milliwatts) {
            full = kept.full_milliwatts;
        }
    }
    return milliwatts >= full ? 1.0f : sqrtf(static_cast<float>(milliwatts) / static_cast<float>(full));
}

Hl2TxLevelRead hl2_tx_level_note(Hl2TxLevels* levels, int band, int milliwatts, float amplitude, const Hl2TxReport& report)
{
    if (band < 0 || band >= kHl2TxBands || milliwatts <= 0 || milliwatts > UINT16_MAX || !(amplitude > 0.0f) ||
        report.fault != Hl2TxFault::None || report.power_readings < kHl2TxLevelMinReadings) {
        return Hl2TxLevelRead::NotRead;
    }
    const float read_milliwatts = 1000.0f * hl2_power_watts(report.forward_code);
    const float read = read_milliwatts / (amplitude * amplitude);
    const bool low = read < kHl2TxFullLeastMilliwatts;
    const float full = low ? kHl2TxFullLeastMilliwatts : fminf(read, UINT16_MAX);
    Hl2TxLevels::Kept* at = nullptr;
    for (Hl2TxLevels::Kept& kept : levels->kept[band]) {
        if (kept.milliwatts == milliwatts) {
            at = &kept;
        }
    }
    if (!at) {
        at = &levels->kept[band][levels->next[band]];
        levels->next[band] = static_cast<uint8_t>((levels->next[band] + 1) % kHl2TxLevelsKept);
    }
    at->milliwatts = static_cast<uint16_t>(milliwatts);
    at->full_milliwatts = static_cast<uint16_t>(lrintf(full));
    if (low) {
        // At least 1: hl2_tx_level_low() says "it read low" by anything but 0, a reading of nothing included.
        levels->low_band = static_cast<uint8_t>(band);
        levels->low_level = static_cast<uint16_t>(milliwatts);
        levels->low_milliwatts = static_cast<uint16_t>(fmaxf(1.0f, fminf(roundf(read_milliwatts), UINT16_MAX)));
    } else if (levels->low_band == band && levels->low_level == milliwatts) {
        levels->low_milliwatts = 0;
    }
    return low ? Hl2TxLevelRead::ReadsLow : Hl2TxLevelRead::Held;
}

int hl2_tx_level_low(const Hl2TxLevels* levels, int band, int milliwatts)
{
    return levels->low_band == band && levels->low_level == milliwatts ? levels->low_milliwatts : 0;
}

void hl2_tx_register_pair(const Hl2TxRegisters& registers, uint32_t sequence, Hl2Register* first, Hl2Register* second)
{
    switch (sequence % 5u) {
        case 0:
            *first = registers.config;
            break;
        case 1:
            *first = registers.lna;
            break;
        case 2:
            *first = registers.drive;
            break;
        case 3:
            *first = registers.buffer;
            break;
        default:
            *first = registers.tx_lna;
            break;
    }
    const uint32_t more = registers.more < 0 ? 0u : registers.more > kHl2TxMoreNcos ? kHl2TxMoreNcos : registers.more;
    const uint32_t turn = sequence % (2u + more);
    *second = turn == 0 ? registers.rx_nco : turn == 1 ? registers.tx_nco : registers.more_nco[turn - 2];
}
