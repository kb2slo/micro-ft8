// hl2_tx: one transmission on an HL2 (components/hl2_tx/include/hl2_tx.h), run against a model of the HL2's
// transmit side as its gateware behaves (docs/architecture/hl2.md, Facts): samples are taken only from keyed
// packets, gathered for the buffer latency, played at 48 kHz, and when they run out the last one is held for the
// PTT hang before the radio unkeys by itself.

#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <vector>

#include "hl2_tx.h"

static int g_fails = 0;

static void expect(bool ok, const char* msg)
{
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

namespace {

constexpr int kRate = 48000;
constexpr int kPacket = HL2_TX_SAMPLES_PER_PACKET;

int64_t us_of(int64_t ticks)  // a tick is one sample period
{
    return ticks * 125 / 6;
}

int64_t ticks_of_ms(int ms)
{
    return static_cast<int64_t>(ms) * kRate / 1000;
}

uint16_t temperature_code(float c)
{
    return static_cast<uint16_t>(lroundf((c * 0.01f + 0.5f) * 4096.0f / 3.26f));
}

struct Sample {
    int16_t i, q;
};

// The power code the N2ADR's detector reads for these watts: hl2_power_watts() the other way round.
uint16_t power_code(float watts)
{
    int lo = 0, hi = 4095;
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        if (hl2_power_watts(static_cast<float>(mid)) < watts) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return static_cast<uint16_t>(lo > 0 && watts - hl2_power_watts(lo - 1.0f) < hl2_power_watts(static_cast<float>(lo)) - watts ? lo - 1 : lo);
}

// The HL2's transmit side. Time is in sample ticks.
struct FakeHl2 {
    enum class State { NotTx, PreTx, PttTx };
    State state = State::NotTx;
    std::deque<Sample> fifo;
    int64_t now = 0;
    int64_t timer = 0;
    Sample last{0, 0};
    bool empty_since_read = true, reported_empty = true;  // the recovery flag, one status read behind
    int64_t reads = 0;
    // What it did.
    std::vector<Sample> played;        // every sample sent to the DAC while transmitting, held ones included
    int64_t first_played_at = -1;
    std::vector<int64_t> on_at, off_at;
    int64_t held = 0;                  // samples played from an empty FIFO
    int64_t dropped_packets = 0;
    // What the test sets.
    bool deaf = false;                 // downstream packets are lost on the way
    float gamma = 0.0f;                // reflected volts over forward volts
    float temperature_c = 35.0f;
    bool inhibit = false;
    bool clipping = false;             // the ADC's overload flag
    bool swap_power_words = false;     // a unit whose sense transformer is wired the other way
    uint16_t forward_word = 0;         // not 0: what the forward word reads, whatever is being played
    float full_scale_watts = 5.0f;     // what this unit puts out for full-scale samples, on this band
    float droop = 0.0f;                // how much less of that, as a share, the smallest samples get: the gain
                                       // of a class-AB amplifier rises with its drive
    float amps_per_root_watt = 0.5f;   // PA current, as a class-AB amplifier draws it: with output volts

    bool on() const { return state != State::NotTx; }

    void receive(bool keyed, const int16_t* iq)
    {
        if (!keyed) {
            return;
        }
        if (deaf) {
            ++dropped_packets;
            return;
        }
        for (int k = 0; k < kPacket; ++k) {
            if (fifo.size() < 4096) {
                fifo.push_back({iq[2 * k], iq[2 * k + 1]});
            }
        }
    }

    void tick()
    {
        switch (state) {
            case State::NotTx:
                if (!fifo.empty()) {
                    state = State::PreTx;
                    timer = ticks_of_ms(kHl2TxLatencyMs) - 1;  // so the first sample plays the latency after this tick
                    on_at.push_back(now);
                }
                break;
            case State::PreTx:
                if (--timer <= 0) {
                    state = State::PttTx;
                    timer = ticks_of_ms(kHl2TxHangMs);
                }
                break;
            case State::PttTx:
                if (!fifo.empty()) {
                    last = fifo.front();
                    fifo.pop_front();
                    timer = ticks_of_ms(kHl2TxHangMs);
                } else {
                    ++held;
                    if (--timer <= 0) {
                        state = State::NotTx;
                        off_at.push_back(now);
                        last = {0, 0};
                        break;
                    }
                }
                if (first_played_at < 0) {
                    first_played_at = now;
                }
                played.push_back(last);
                break;
        }
        if (fifo.empty()) {
            empty_since_read = true;
        }
        ++now;
    }

    void advance(int64_t ticks)
    {
        for (int64_t i = 0; i < ticks; ++i) {
            tick();
        }
    }

    // The status words as they stand: address 0 is read afresh every other packet.
    Hl2Telemetry telemetry()
    {
        Hl2Telemetry t{};
        t.seen = 0x07;
        if ((reads++ & 1) == 0) {
            reported_empty = empty_since_read;
            empty_since_read = fifo.empty();
        }
        t.tx_fifo_recovery = reported_empty;
        t.tx_fifo_count = static_cast<uint8_t>(fifo.size() / 32 > 127 ? 127 : fifo.size() / 32);
        t.tx_inhibited = inhibit;
        t.adc_clipped = clipping;
        t.temperature_code = temperature_code(temperature_c);
        const float volts = state == State::PttTx ? hypotf(last.i, last.q) / 32767.0f : 0.0f;  // of full output
        const float watts = full_scale_watts * (1.0f - droop * (1.0f - volts)) * volts * volts;
        const uint16_t forward = power_code(watts);
        const uint16_t reverse = power_code(watts * gamma * gamma);
        t.bias_code = static_cast<uint16_t>(lroundf(amps_per_root_watt * sqrtf(watts) / hl2_pa_current_a(1.0f)));
        t.forward_code = forward_word ? forward_word : swap_power_words ? reverse : forward;
        t.reverse_code = swap_power_words ? forward : reverse;
        return t;
    }
};

// A station: the session, the radio, and the packets between them, one every 126 ticks.
struct Bench {
    Hl2Tx tx;
    FakeHl2 hl2;
    int keyed_packets = 0;
    int64_t last_keyed_at = -1;

    Bench() { hl2_tx_init(&tx); }

    void packet()
    {
        int16_t iq[2 * kPacket];
        const bool keyed = hl2_tx_packet(&tx, us_of(hl2.now), hl2.telemetry(), iq);
        if (keyed) {
            ++keyed_packets;
            last_keyed_at = hl2.now;
        }
        hl2.receive(keyed, iq);
    }

    void run(int64_t ticks)
    {
        for (int64_t done = 0; done < ticks; done += kPacket) {
            packet();
            hl2.advance(kPacket);
        }
    }

    void stall(int64_t ticks) { hl2.advance(ticks); }  // the radio runs on; nothing is sent

    void run_until_idle(int64_t limit_ticks = 20 * kRate)
    {
        const int64_t until = hl2.now + limit_ticks;
        while (hl2.now < until && (tx.state != Hl2TxState::Idle || hl2.on())) {
            run(kPacket);
        }
    }
};

const uint8_t kFt8Tones[79] = {3, 1, 4, 0, 6, 5, 2, 0, 7, 1, 2, 3, 4, 5, 6, 7, 0, 1, 7, 6, 5, 4, 3, 2, 1, 0, 3,
                               5, 7, 2, 4, 6, 1, 0, 3, 3, 1, 4, 0, 6, 5, 2, 2, 5, 0, 7, 3, 1, 6, 4, 4, 1, 6, 3,
                               7, 0, 5, 2, 0, 0, 7, 7, 1, 2, 6, 5, 3, 4, 2, 1, 0, 6, 3, 1, 4, 0, 6, 5, 2};

Hl2TxRequest ft8_at(int64_t first_tone_tick)
{
    Hl2TxRequest r{};
    r.symbols = kFt8Tones;
    r.n_symbols = 79;
    r.base_hz = 1500.0f;
    r.samples_per_symbol = 7680;
    r.bt = kGfskTxBtFt8;
    r.first_tone_us = us_of(first_tone_tick);
    r.amplitude = 1.0f;
    return r;
}

// The waveform as the HL2 should be handed it: 16 bits, Q the other way round.
std::vector<Sample> expected_waveform(const Hl2TxRequest& r, float amplitude)
{
    static GfskTx g;
    std::vector<Sample> out;
    gfsk_tx_begin(&g, r.symbols, r.n_symbols, r.base_hz, r.samples_per_symbol, r.bt, kRate);
    float frame[2];
    while (gfsk_tx_read(&g, frame, 1) == 1) {
        out.push_back({static_cast<int16_t>(lrintf(frame[0] * amplitude * 32767.0f)),
                       static_cast<int16_t>(lrintf(-frame[1] * amplitude * 32767.0f))});
    }
    return out;
}

bool same(const Sample& a, const Sample& b)
{
    return a.i == b.i && a.q == b.q;
}

void test_clean_transmission()
{
    Bench b;
    const int64_t first_tone = ticks_of_ms(500);
    const Hl2TxRequest request = ft8_at(first_tone);
    expect(hl2_tx_begin(&b.tx, request, b.hl2.telemetry(), 0) == Hl2TxFault::None, "a transmission arms");
    expect(hl2_tx_begin(&b.tx, request, b.hl2.telemetry(), 0) == Hl2TxFault::Busy, "and a second is refused while it is");
    b.run(ticks_of_ms(430));
    expect(b.keyed_packets == 0 && !b.hl2.on(), "nothing is keyed until the lead-in and the latency before the first tone");
    b.run_until_idle();

    const std::vector<Sample> want = expected_waveform(request, 1.0f);
    expect(want.size() == 79u * 7680u, "the waveform is 79 symbols");
    expect(b.hl2.on_at.size() == 1 && b.hl2.off_at.size() == 1, "the radio keyed once and unkeyed by itself");
    const int64_t keyed_at = b.hl2.on_at.empty() ? 0 : b.hl2.on_at[0];
    expect(keyed_at >= ticks_of_ms(440) && keyed_at < ticks_of_ms(440) + kPacket + 1,
           "keyed 60 ms before the first tone: 40 ms of latency and 20 ms of silence");
    // The radio plays from the latency after it keyed: silence up to the first tone, the waveform, the tail.
    const int64_t silence = first_tone - b.hl2.first_played_at;
    expect(silence >= ticks_of_ms(kHl2TxLeadInMs) - kPacket - 1 && silence <= ticks_of_ms(kHl2TxLeadInMs) + 1,
           "the first tone plays at the moment asked for, to the sample");
    bool quiet = true, exact = silence >= 0 && b.hl2.played.size() >= static_cast<size_t>(silence) + want.size();
    for (int64_t k = 0; k < silence && static_cast<size_t>(k) < b.hl2.played.size(); ++k) {
        quiet = quiet && b.hl2.played[static_cast<size_t>(k)].i == 0 && b.hl2.played[static_cast<size_t>(k)].q == 0;
    }
    for (size_t k = 0; exact && k < want.size(); ++k) {
        exact = same(b.hl2.played[static_cast<size_t>(silence) + k], want[k]);
    }
    expect(quiet, "before it the radio is keyed and silent");
    expect(exact, "then every sample of the waveform, 16-bit, Q the other way round, none missing and none repeated");
    bool tail_quiet = true;
    for (size_t k = static_cast<size_t>(silence < 0 ? 0 : silence) + want.size(); k < b.hl2.played.size(); ++k) {
        tail_quiet = tail_quiet && b.hl2.played[k].i == 0 && b.hl2.played[k].q == 0;
    }
    expect(tail_quiet, "and nothing but zeros after it: the sample the HL2 holds through the hang is silence");
    const int64_t off = b.hl2.off_at.empty() ? 0 : b.hl2.off_at[0];
    const int64_t tones_end = first_tone + static_cast<int64_t>(want.size());
    expect(off > tones_end && off <= tones_end + kHl2TxTailSamples + kPacket + ticks_of_ms(kHl2TxHangMs) + 1,
           "it unkeys a tail and a hang after the last tone");

    const Hl2TxReport& r = b.tx.report;
    expect(b.tx.state == Hl2TxState::Idle && r.fault == Hl2TxFault::None && !r.stopped, "the session ends idle, with no fault");
    expect(r.tone_samples == want.size() && r.start_late_us == 0, "having handed over every tone sample, on time");
    expect(r.keyed_packets == static_cast<uint32_t>(b.keyed_packets) && r.max_gap_us <= us_of(kPacket) + 1,
           "in packets one packet apart");
    expect(r.fifo_min >= 1920 - 2 * kPacket && r.fifo_max <= 1920 + 2 * kPacket,
           "and the HL2's FIFO stayed about its 40 ms deep throughout");
    expect(b.hl2.held == ticks_of_ms(kHl2TxHangMs), "the only held samples are the hang's, at the end");
    expect(static_cast<int64_t>(b.keyed_packets) * kPacket - silence - static_cast<int64_t>(want.size()) >= kHl2TxTailSamples,
           "and at least a packet of keyed zeros followed the last tone sample");

    // And again, FT4, straight after: the session is reusable.
    static const uint8_t ft4[105] = {0, 1, 3, 2, 1, 0, 2, 3, 3, 1, 0, 2, 2, 0, 1, 3};
    Hl2TxRequest again{ft4, 105, 600.0f, 2304, kGfskTxBtFt4, us_of(b.hl2.now + ticks_of_ms(500)), 1.0f};
    expect(hl2_tx_begin(&b.tx, again, b.hl2.telemetry(), us_of(b.hl2.now)) == Hl2TxFault::None, "a second transmission arms after the first");
    b.run_until_idle();
    expect(b.tx.report.fault == Hl2TxFault::None && b.tx.report.tone_samples == 105u * 2304u && b.hl2.off_at.size() == 2,
           "and FT4 goes out whole too");
}

// The keyed silence ahead of the first tone is the request's, for an amplifier keyed from the HL2 (hl2_tx.h,
// kHl2TxLeadInMs): never less than the HL2's own, and the first tone is on time whatever it is.
void test_lead_in()
{
    Bench b;
    const int64_t first_tone = ticks_of_ms(500);
    Hl2TxRequest r = ft8_at(first_tone);
    r.lead_in_ms = 210;  // a minimum TX delay of 250 ms: the latency is the other 40
    expect(hl2_tx_begin(&b.tx, r, b.hl2.telemetry(), 0) == Hl2TxFault::None, "a transmission with a longer lead-in arms");
    b.run(ticks_of_ms(240));
    expect(b.keyed_packets == 0 && !b.hl2.on(), "nothing is keyed until 250 ms before the first tone");
    b.run_until_idle();
    const int64_t keyed_at = b.hl2.on_at.empty() ? 0 : b.hl2.on_at[0];
    expect(keyed_at >= ticks_of_ms(250) && keyed_at < ticks_of_ms(250) + kPacket + 1, "it keys 250 ms before the first tone");
    const int64_t silence = first_tone - b.hl2.first_played_at;
    expect(silence >= ticks_of_ms(210) - kPacket - 1 && silence <= ticks_of_ms(210) + 1 && b.tx.report.start_late_us == 0,
           "plays 210 ms of silence, and the first tone is still on time");
    expect(b.tx.report.key_to_rf_us > 247000 && b.tx.report.key_to_rf_us <= 250000, "and its report says it keyed 250 ms ahead of RF");
    const std::vector<Sample> want = expected_waveform(r, 1.0f);
    bool exact = silence >= 0 && b.hl2.played.size() >= static_cast<size_t>(silence) + want.size();
    for (size_t k = 0; exact && k < want.size(); ++k) {
        exact = same(b.hl2.played[static_cast<size_t>(silence) + k], want[k]);
    }
    expect(exact && b.tx.report.fault == Hl2TxFault::None && b.tx.report.tone_samples == 79u * 7680u, "to the sample, and whole");

    Bench least;
    Hl2TxRequest shorter = ft8_at(first_tone);
    shorter.lead_in_ms = 5;  // a delay under the HL2's own 60 ms
    hl2_tx_begin(&least.tx, shorter, least.hl2.telemetry(), 0);
    least.run_until_idle();
    const int64_t least_keyed = least.hl2.on_at.empty() ? 0 : least.hl2.on_at[0];
    expect(least_keyed >= ticks_of_ms(440) && least_keyed < ticks_of_ms(440) + kPacket + 1 &&
               least.tx.report.key_to_rf_us > 57000 && least.tx.report.key_to_rf_us <= 60000,
           "asked for less than its own 20 ms, it still keys 60 ms before the first tone");

    Bench most;
    Hl2TxRequest longer = ft8_at(ticks_of_ms(800));
    longer.lead_in_ms = kHl2TxMaxLeadInMs;
    expect(hl2_tx_begin(&most.tx, longer, most.hl2.telemetry(), 0) == Hl2TxFault::None, "half a second of lead-in is taken");
    most.run_until_idle();
    expect(most.tx.report.fault == Hl2TxFault::None && most.tx.report.tone_samples == 79u * 7680u, "and goes out whole");
    longer.lead_in_ms = kHl2TxMaxLeadInMs + 1;
    longer.first_tone_us = us_of(most.hl2.now + ticks_of_ms(800));
    expect(hl2_tx_begin(&most.tx, longer, most.hl2.telemetry(), us_of(most.hl2.now)) == Hl2TxFault::Signal, "more is refused, not clamped");

    // Handed over too late for the whole lead-in, it keys at once and the tone is not late for that: the
    // silence is what is shortened, as far as the HL2's own least.
    Bench late;
    late.run(ticks_of_ms(100));
    Hl2TxRequest tight = ft8_at(late.hl2.now + ticks_of_ms(150));
    tight.lead_in_ms = 210;
    const int64_t begun = late.hl2.now;
    hl2_tx_begin(&late.tx, tight, late.hl2.telemetry(), us_of(late.hl2.now));
    late.run_until_idle();
    expect(late.hl2.on_at.size() == 1 && late.hl2.on_at[0] <= begun + 1 && late.tx.report.start_late_us == 0 &&
               late.tx.report.fault == Hl2TxFault::None,
           "begun 150 ms ahead with 250 ms asked for, it keys with its first packet and the first tone is on time");
    expect(late.tx.report.key_to_rf_us > 147000 && late.tx.report.key_to_rf_us <= 150000, "and its report says 150 ms, which is what it got");
}

void test_begun_late()
{
    Bench b;
    b.run(ticks_of_ms(100));
    const int64_t first_tone = b.hl2.now + ticks_of_ms(20);  // asked for in 20 ms: less than the latency alone
    expect(hl2_tx_begin(&b.tx, ft8_at(first_tone), b.hl2.telemetry(), us_of(b.hl2.now)) == Hl2TxFault::None, "a late start arms");
    const int64_t begun = b.hl2.now;
    b.run_until_idle();
    expect(b.hl2.on_at.size() == 1 && b.hl2.on_at[0] <= begun + 1, "and keys with its first packet");
    expect(b.hl2.on_at.size() == 1 && b.hl2.first_played_at == b.hl2.on_at[0] + ticks_of_ms(kHl2TxLatencyMs) &&
               b.tx.report.start_late_us >= 19000 && b.tx.report.start_late_us <= 21000,
           "its first tone as soon as the latency allows, 20 ms after the moment asked for, and it says so");
    expect(b.tx.report.tone_samples == 79u * 7680u && b.tx.report.fault == Hl2TxFault::None, "still whole");

    // Later than the caller's own end of the transmission allows for, it never keys: a transmission cut short at
    // its end would count as sent.
    Bench late;
    late.run(ticks_of_ms(100));
    hl2_tx_begin(&late.tx, ft8_at(late.hl2.now), late.hl2.telemetry(), us_of(late.hl2.now));  // wanted now: 40 ms late
    late.run(ticks_of_ms(1000));
    expect(late.keyed_packets == 0 && late.hl2.on_at.empty() && late.tx.state == Hl2TxState::Idle &&
               late.tx.report.fault == Hl2TxFault::Gap,
           "a start more than 30 ms late is not made at all: the radio never keys, and the fault says why");
    expect(late.tx.report.start_late_us >= 39000 && late.tx.report.start_late_us <= 41000, "the report says how late");

    Bench stalled;  // armed in good time, and the writer stalls across the moment it should have keyed
    hl2_tx_begin(&stalled.tx, ft8_at(ticks_of_ms(500)), stalled.hl2.telemetry(), 0);
    stalled.run(ticks_of_ms(430));
    stalled.stall(ticks_of_ms(70));  // to the first tone's own moment: 40 ms past when it had to be sent
    stalled.run(ticks_of_ms(1000));
    expect(stalled.keyed_packets == 0 && stalled.hl2.on_at.empty() && stalled.tx.report.fault == Hl2TxFault::Gap,
           "nor is one whose writer stalled across the moment of keying");
    Bench brief;
    hl2_tx_begin(&brief.tx, ft8_at(ticks_of_ms(500)), brief.hl2.telemetry(), 0);
    brief.run(ticks_of_ms(430));
    brief.stall(ticks_of_ms(50));  // 20 ms past
    brief.run_until_idle();
    expect(brief.tx.report.fault == Hl2TxFault::None && brief.tx.report.tone_samples == 79u * 7680u &&
               brief.tx.report.start_late_us >= 19000 && brief.tx.report.start_late_us <= 23000,
           "a stall that leaves it 20 ms late still keys, and the transmission is whole");
}

void test_stalled_writer()
{
    // A short stall: the FIFO absorbs it.
    Bench brief;
    hl2_tx_begin(&brief.tx, ft8_at(ticks_of_ms(500)), brief.hl2.telemetry(), 0);
    brief.run(ticks_of_ms(2000));
    brief.stall(ticks_of_ms(20));
    for (int i = 0; i < 8; ++i) {
        brief.packet();  // the packets that queued up behind the stall, all at once: 20 ms is 7.6 of them
    }
    brief.run_until_idle();
    expect(brief.tx.report.fault == Hl2TxFault::None && brief.tx.report.tone_samples == 79u * 7680u &&
               brief.hl2.held == ticks_of_ms(kHl2TxHangMs) && brief.tx.report.max_gap_us >= 20000,
           "a 20 ms stall, made up afterwards, costs nothing: no sample held, the transmission whole");

    // A long one: the transmission ends, and nothing more is keyed.
    Bench b;
    hl2_tx_begin(&b.tx, ft8_at(ticks_of_ms(500)), b.hl2.telemetry(), 0);
    b.run(ticks_of_ms(2000));
    const int64_t stalled_at = b.hl2.now;
    const int keyed_before = b.keyed_packets;
    b.stall(ticks_of_ms(kHl2TxGapMs + 5));
    b.run(ticks_of_ms(1000));
    expect(b.tx.state == Hl2TxState::Idle && b.tx.report.fault == Hl2TxFault::Gap,
           "a writer 35 ms behind ends the transmission");
    expect(b.keyed_packets == keyed_before, "with no keyed packet after the gap: it is never filled");
    expect(b.hl2.off_at.size() == 1 && b.hl2.off_at[0] <= stalled_at + ticks_of_ms(kHl2TxLatencyMs + kHl2TxHangMs) + kPacket,
           "so the radio unkeys by itself, within its latency and hang of the last sample");
    b.run(ticks_of_ms(3000));
    expect(b.hl2.on_at.size() == 1 && !b.hl2.on(), "and stays unkeyed");
    expect(hl2_tx_begin(&b.tx, ft8_at(b.hl2.now + ticks_of_ms(500)), b.hl2.telemetry(), us_of(b.hl2.now)) == Hl2TxFault::None,
           "a gap latches nothing: the next transmission arms");
}

void test_fifo_dry()
{
    Bench b;
    hl2_tx_begin(&b.tx, ft8_at(ticks_of_ms(500)), b.hl2.telemetry(), 0);
    b.run(ticks_of_ms(2000));
    expect(b.tx.state == Hl2TxState::Keyed, "keyed, two seconds in");
    b.hl2.deaf = true;  // our packets stop arriving, though we keep sending them
    b.run(ticks_of_ms(200));
    expect(b.tx.state == Hl2TxState::Idle && b.tx.report.fault == Hl2TxFault::FifoDry,
           "the HL2 reporting its FIFO ran dry ends the transmission");
    const int64_t dropped = b.hl2.dropped_packets;
    b.hl2.deaf = false;
    b.run(ticks_of_ms(500));
    expect(b.hl2.dropped_packets == dropped && b.hl2.on_at.size() == 1 && !b.hl2.on(),
           "and nothing more is keyed, heard or not");

    // The flag reads set before a transmission, when the FIFO is empty because nothing was sent: not a fault.
    Bench fresh;
    expect(fresh.hl2.telemetry().tx_fifo_recovery, "an idle HL2 reports the flag set");
    hl2_tx_begin(&fresh.tx, ft8_at(ticks_of_ms(500)), fresh.hl2.telemetry(), 0);
    fresh.run_until_idle();
    expect(fresh.tx.report.fault == Hl2TxFault::None, "which a transmission's first packets do not mistake for a dry FIFO");
}

void test_swr_latch()
{
    Bench b;
    b.hl2.gamma = 0.6f;  // SWR 4
    const int64_t first_tone = ticks_of_ms(500);
    hl2_tx_begin(&b.tx, ft8_at(first_tone), b.hl2.telemetry(), 0);
    b.run_until_idle();
    expect(b.tx.swr_latched && b.tx.report.fault == Hl2TxFault::Swr, "SWR 4 for 100 ms trips the latch");
    const int64_t off = b.hl2.off_at.empty() ? 0 : b.hl2.off_at[0];
    expect(off > first_tone + ticks_of_ms(kHl2TxSwrTripMs) && off < first_tone + ticks_of_ms(250),
           "and RF is off a quarter of a second into the tones, not 12.6 s");
    // It ramps down: the last non-zero samples fall away, none is cut at full amplitude.
    size_t last_loud = 0;
    for (size_t k = 0; k < b.hl2.played.size(); ++k) {
        if (hypotf(b.hl2.played[k].i, b.hl2.played[k].q) > 0.9f * 32767.0f) {
            last_loud = k;
        }
    }
    bool falls = last_loud + 300 < b.hl2.played.size();
    for (size_t k = last_loud + 1; falls && k < last_loud + 240; ++k) {
        falls = hypotf(b.hl2.played[k].i, b.hl2.played[k].q) <= hypotf(b.hl2.played[k - 1].i, b.hl2.played[k - 1].q) + 1.5f;
    }
    expect(falls && b.hl2.played[last_loud + 260].i == 0 && b.hl2.played[last_loud + 260].q == 0,
           "the carrier ramps down over 5 ms and ends on zeros");
    float watts = 0.0f, swr = 0.0f;
    expect(hl2_tx_power_swr(&b.tx, &watts, &swr) && fabsf(watts - 5.0f) < 0.05f && fabsf(swr - 4.0f) < 0.05f,
           "the readout is what it read before the trip: 5.0 W forward at SWR 4.0");

    const int64_t now = b.hl2.now;
    expect(hl2_tx_begin(&b.tx, ft8_at(now + ticks_of_ms(500)), b.hl2.telemetry(), us_of(now)) == Hl2TxFault::SwrLatched,
           "latched, nothing transmits");
    b.run(ticks_of_ms(1000));
    expect(b.hl2.on_at.size() == 1, "nothing at all");
    hl2_tx_clear_latches(&b.tx);
    b.hl2.gamma = 0.2f;  // SWR 1.5
    expect(hl2_tx_begin(&b.tx, ft8_at(b.hl2.now + ticks_of_ms(500)), b.hl2.telemetry(), us_of(b.hl2.now)) == Hl2TxFault::None,
           "until the operator clears the latch");
    b.run_until_idle();
    expect(!b.tx.swr_latched && b.tx.report.fault == Hl2TxFault::None && b.tx.report.tone_samples == 79u * 7680u,
           "and into SWR 1.5 the transmission goes out whole");

    Bench swapped;
    swapped.hl2.gamma = 0.6f;
    swapped.hl2.swap_power_words = true;
    hl2_tx_begin(&swapped.tx, ft8_at(ticks_of_ms(500)), swapped.hl2.telemetry(), 0);
    swapped.run_until_idle();
    expect(swapped.tx.swr_latched, "a unit with the two power words the other way round trips the same");
    expect(swapped.tx.report.power_words_swapped, "and its report says which word read as forward");

    Bench quiet;  // 12 mW: under the 50 mW the ratio is believed from
    quiet.hl2.gamma = 0.9f;
    Hl2TxRequest low = ft8_at(ticks_of_ms(500));
    low.amplitude = sqrtf(0.012f / 5.0f);
    hl2_tx_begin(&quiet.tx, low, quiet.hl2.telemetry(), 0);
    quiet.run_until_idle();
    float w = 0.0f, s = 0.0f;
    expect(!quiet.tx.swr_latched && quiet.tx.report.fault == Hl2TxFault::None && !hl2_tx_power_swr(&quiet.tx, &w, &s),
           "below the least forward power the ratio is not read: no trip, and no readout");

    Bench half;  // half a watt into SWR 3.2: the detector's two codes are 0.48 apart there, which alone reads 2.8
    half.hl2.gamma = 0.52f;
    Hl2TxRequest half_watt = ft8_at(ticks_of_ms(500));
    half_watt.amplitude = sqrtf(0.5f / 5.0f);
    hl2_tx_begin(&half.tx, half_watt, half.hl2.telemetry(), 0);
    half.run_until_idle();
    expect(half.tx.swr_latched && half.tx.report.fault == Hl2TxFault::Swr && hl2_tx_power_swr(&half.tx, &w, &s) &&
               fabsf(w - 0.5f) < 0.02f && fabsf(s - 3.17f) < 0.08f,
           "SWR 3.2 trips at half a watt as it does at five: the ratio is of the two powers, not the two codes");

    Bench spike;
    hl2_tx_begin(&spike.tx, ft8_at(ticks_of_ms(500)), spike.hl2.telemetry(), 0);
    spike.run(ticks_of_ms(1000));
    spike.hl2.gamma = 0.8f;
    spike.run(ticks_of_ms(kHl2TxSwrTripMs - 20));
    spike.hl2.gamma = 0.1f;
    spike.run_until_idle();
    expect(!spike.tx.swr_latched && spike.tx.report.fault == Hl2TxFault::None, "80 ms of high SWR, then normal, does not trip");
}

// The forward latch (hl2_tx.h, kHl2TxForwardFromMilliwatts): no forward power read at a level that should show some.
void test_forward_latch()
{
    Bench b;
    b.hl2.full_scale_watts = 0.0f;  // a meter that reads nothing, or an amplifier that puts nothing out
    const int64_t first_tone = ticks_of_ms(500);
    Hl2TxRequest r = ft8_at(first_tone);
    r.milliwatts = 500;
    r.amplitude = 0.25f;  // as a first transmission at 0.5 W is sent: from 8 W of full scale
    hl2_tx_begin(&b.tx, r, b.hl2.telemetry(), 0);
    b.run_until_idle();
    expect(b.tx.forward_latched && !b.tx.swr_latched && b.tx.report.fault == Hl2TxFault::NoForward,
           "at 0.5 W, a carrier that reads no forward power sets the forward latch");
    const int64_t off = b.hl2.off_at.empty() ? 0 : b.hl2.off_at[0];
    expect(off > first_tone + ticks_of_ms(500) && off < first_tone + ticks_of_ms(750),
           "and RF is off some 0.6 s into the tones, not 12.6 s");
    float w = 0.0f, s = 0.0f;
    expect(!hl2_tx_power_swr(&b.tx, &w, &s), "with no power to show");
    Hl2TxLevels levels;
    hl2_tx_levels_init(&levels);
    expect(hl2_tx_level_note(&levels, 5, 500, r.amplitude, b.tx.report) == Hl2TxLevelRead::NotRead, "nor a reading of the level");

    r.first_tone_us = us_of(b.hl2.now + ticks_of_ms(500));
    expect(hl2_tx_begin(&b.tx, r, b.hl2.telemetry(), us_of(b.hl2.now)) == Hl2TxFault::NoForward, "latched, nothing transmits");
    b.run(ticks_of_ms(1000));
    expect(b.hl2.on_at.size() == 1, "nothing at all");
    hl2_tx_clear_latches(&b.tx);
    b.hl2.full_scale_watts = 7.2f;
    r.first_tone_us = us_of(b.hl2.now + ticks_of_ms(500));
    expect(hl2_tx_begin(&b.tx, r, b.hl2.telemetry(), us_of(b.hl2.now)) == Hl2TxFault::None, "until the operator clears the latch");
    b.run_until_idle();
    expect(!b.tx.forward_latched && b.tx.report.fault == Hl2TxFault::None && b.tx.report.tone_samples == 79u * 7680u,
           "and with power read the transmission goes out whole");

    // What is not a blind meter: a weak band's low first transmission, and the levels under half a watt.
    Bench weak;
    weak.hl2.full_scale_watts = 1.0f;
    Hl2TxRequest first = ft8_at(ticks_of_ms(500));
    first.milliwatts = 500;
    first.amplitude = 0.25f;
    hl2_tx_begin(&weak.tx, first, weak.hl2.telemetry(), 0);
    weak.run_until_idle();
    expect(!weak.tx.forward_latched && weak.tx.report.fault == Hl2TxFault::None && hl2_tx_power_swr(&weak.tx, &w, &s) && w > 0.055f && w < 0.07f,
           "0.06 W read at the 0.5 W level, a first transmission on a band with 1 W of full scale, does not set it");
    Bench tenth;
    tenth.hl2.full_scale_watts = 0.0f;
    Hl2TxRequest small = ft8_at(ticks_of_ms(500));
    small.milliwatts = 100;
    small.amplitude = 0.11f;
    hl2_tx_begin(&tenth.tx, small, tenth.hl2.telemetry(), 0);
    tenth.run_until_idle();
    expect(!tenth.tx.forward_latched && tenth.tx.report.fault == Hl2TxFault::None && tenth.tx.report.tone_samples == 79u * 7680u,
           "nor is it kept at 0.1 W or the bench level, where a first transmission may fairly read under 0.05 W");

    // A meter that reads, then stops reading, is the standing-wave latch's and the level's business, not this one's.
    Bench fades;
    fades.hl2.full_scale_watts = 7.2f;
    Hl2TxRequest whole = ft8_at(ticks_of_ms(500));
    whole.milliwatts = 5000;
    hl2_tx_begin(&fades.tx, whole, fades.hl2.telemetry(), 0);
    fades.run(ticks_of_ms(3000));
    fades.hl2.full_scale_watts = 0.0f;
    fades.run_until_idle();
    expect(!fades.tx.forward_latched && fades.tx.report.fault == Hl2TxFault::None,
           "it is the carrier's first half second that is read: one that read well then is not stopped later");
}

void test_radio_refuses()
{
    Bench hot;
    hot.hl2.temperature_c = 51.0f;
    expect(hl2_tx_begin(&hot.tx, ft8_at(ticks_of_ms(500)), hot.hl2.telemetry(), 0) == Hl2TxFault::Temperature,
           "an HL2 at 51 C does not transmit");
    hot.hl2.temperature_c = 49.0f;
    expect(hl2_tx_begin(&hot.tx, ft8_at(ticks_of_ms(500)), hot.hl2.telemetry(), 0) == Hl2TxFault::None, "at 49 C it does");
    hot.run(ticks_of_ms(3000));
    hot.hl2.temperature_c = 52.0f;
    const int64_t at = hot.hl2.now;
    hot.run_until_idle();
    expect(hot.tx.report.fault == Hl2TxFault::Temperature && !hot.tx.swr_latched && hot.hl2.off_at.size() == 1 &&
               hot.hl2.off_at[0] > at + ticks_of_ms(kHl2TxTemperatureTripMs) && hot.hl2.off_at[0] < at + ticks_of_ms(200),
           "and one that reads over the limit for 100 ms mid-transmission is wound down, off the air within 200 ms");

    // What this unit's words read in the first packets after it is keyed: 250 C and 5 W, with nothing yet played.
    Bench glitch;
    hl2_tx_begin(&glitch.tx, ft8_at(ticks_of_ms(500)), glitch.hl2.telemetry(), 0);
    while (glitch.keyed_packets == 0) {
        glitch.run(kPacket);
    }
    glitch.hl2.temperature_c = 250.0f;
    glitch.hl2.forward_word = 3392;
    glitch.run(ticks_of_ms(12));
    glitch.hl2.temperature_c = 35.0f;
    glitch.hl2.forward_word = 0;
    glitch.run_until_idle();
    const Hl2TxReport& g = glitch.tx.report;
    expect(g.fault == Hl2TxFault::None && g.tone_samples == 79u * 7680u,
           "readings of 250 C and 5 W in the first 12 ms after keying end nothing: the transmission is whole");
    expect(g.hot_packets >= 4 && g.hot_packets <= 6 && g.max_temperature_c < 36.0f && g.forward_code < 3392,
           "they are counted, and are not the report's temperature or its power");

    Bench unknown;
    Hl2Telemetry none{};
    expect(hl2_tx_begin(&unknown.tx, ft8_at(ticks_of_ms(500)), none, 0) == Hl2TxFault::Temperature,
           "an HL2 that has not reported a temperature does not transmit");

    Hl2Telemetry unread = unknown.hl2.telemetry();
    unread.temperature_code = 0;
    expect(hl2_tx_begin(&unknown.tx, ft8_at(ticks_of_ms(500)), unread, 0) == Hl2TxFault::Temperature,
           "nor one whose temperature word is still 0: a sensor not yet read, not an HL2 at -50 C");

    Bench inhibited;
    inhibited.hl2.inhibit = true;
    expect(hl2_tx_begin(&inhibited.tx, ft8_at(ticks_of_ms(500)), inhibited.hl2.telemetry(), 0) == Hl2TxFault::Inhibited,
           "nor one whose TX inhibit input is on");

    Bench warms;  // armed cool, hot by the time it would key
    hl2_tx_begin(&warms.tx, ft8_at(ticks_of_ms(500)), warms.hl2.telemetry(), 0);
    warms.hl2.temperature_c = 60.0f;
    warms.run(ticks_of_ms(1000));
    expect(warms.keyed_packets == 0 && warms.tx.report.fault == Hl2TxFault::Temperature && warms.tx.state == Hl2TxState::Idle,
           "the check is made again at the moment of keying");

    Bench b;
    Hl2TxRequest bad = ft8_at(ticks_of_ms(500));
    bad.n_symbols = 0;
    expect(hl2_tx_begin(&b.tx, bad, b.hl2.telemetry(), 0) == Hl2TxFault::Signal, "no symbols is refused");
    bad = ft8_at(ticks_of_ms(500));
    bad.base_hz = 23990.0f;
    expect(hl2_tx_begin(&b.tx, bad, b.hl2.telemetry(), 0) == Hl2TxFault::Signal && b.tx.state == Hl2TxState::Idle,
           "and so is a tone past the edge of the sampled band");
    for (float level : {0.0f, -0.5f, 1.01f, NAN}) {
        bad = ft8_at(ticks_of_ms(500));
        bad.amplitude = level;
        expect(hl2_tx_begin(&b.tx, bad, b.hl2.telemetry(), 0) == Hl2TxFault::Signal && b.tx.state == Hl2TxState::Idle,
               "and so is no level, or one over full scale: it is not clamped to one that was not asked for");
    }
}

// A level is this transmission's alone (docs/architecture/hl2.md, Transmit): the samples' amplitude.
void test_levels()
{
    Bench b;
    b.hl2.gamma = 0.2f;
    float last_w = 0.0f;
    for (float watts : {0.5f, 2.0f, 0.1f}) {  // one after another on one session: up, then down
        Hl2TxRequest r = ft8_at(b.hl2.now + ticks_of_ms(500));
        r.amplitude = sqrtf(watts / 5.0f);
        expect(hl2_tx_begin(&b.tx, r, b.hl2.telemetry(), us_of(b.hl2.now)) == Hl2TxFault::None, "a level arms");
        const size_t before = b.hl2.played.size();
        b.run_until_idle();
        int16_t peak = 0;
        for (size_t i = before; i < b.hl2.played.size(); ++i) {
            peak = std::max<int16_t>(peak, static_cast<int16_t>(abs(b.hl2.played[i].i)));
        }
        expect(abs(peak - lrintf(r.amplitude * 32767.0f)) <= 1, "the samples peak at that level's amplitude");
        float w = 0.0f, swr = 0.0f;
        expect(b.tx.report.fault == Hl2TxFault::None && hl2_tx_power_swr(&b.tx, &w, &swr) && fabsf(w - watts) < 0.02f * watts + 0.002f,
               "and the HL2 reads that power forward");
        expect(w != last_w, "each transmission is at its own level, not the last one's");
        last_w = w;
    }
}

// One transmission at the level kept for this band, and what it teaches the next. Returns the watts it read.
float transmit_at(Bench* b, Hl2TxLevels* levels, int band, int milliwatts, Hl2TxLevelRead* read = nullptr, float* sent_at = nullptr)
{
    Hl2TxRequest r = ft8_at(b->hl2.now + ticks_of_ms(500));
    r.amplitude = hl2_tx_level_amplitude(levels, band, milliwatts);
    r.milliwatts = milliwatts;
    if (sent_at) {
        *sent_at = r.amplitude;
    }
    if (hl2_tx_begin(&b->tx, r, b->hl2.telemetry(), us_of(b->hl2.now)) != Hl2TxFault::None) {
        return -1.0f;
    }
    b->run_until_idle();
    const Hl2TxLevelRead got = hl2_tx_level_note(levels, band, milliwatts, r.amplitude, b->tx.report);
    if (read) {
        *read = got;
    }
    return hl2_power_watts(b->tx.report.forward_code);
}

// Output is held to the level asked for by the HL2's own forward reading (hl2_tx.h, Hl2TxLevels).
void test_level_hold()
{
    const uint32_t dials[] = {1840000, 3573000, 5357000, 7074000, 10136000, 14074000, 18100000, 21074000, 24915000, 28074000};
    bool in_order = true;
    for (int k = 0; k < kHl2TxBands; ++k) {
        in_order = in_order && hl2_tx_band(dials[k]) == k && hl2_tx_band(dials[k] + 3000) == k;
    }
    expect(in_order && hl2_tx_band(0) == 0 && hl2_tx_band(38000000) == kHl2TxBands - 1,
           "each FT8 dial from 160 m to 10 m is its own band, and a frequency past either end is the end band");

    Hl2TxLevels levels;
    hl2_tx_levels_init(&levels);
    expect(hl2_tx_level_amplitude(&levels, 5, 0) == 0.0f && hl2_tx_level_amplitude(&levels, 5, -3) == 0.0f &&
               hl2_tx_level_amplitude(&levels, -1, 500) == 0.0f && hl2_tx_level_amplitude(&levels, kHl2TxBands, 500) == 0.0f,
           "no level, or no such band, is no amplitude");
    expect(fabsf(hl2_tx_level_amplitude(&levels, 5, 2000) - 0.5f) < 1e-6f,
           "a band and level never read start from 8 W of full scale: 2 W is half the amplitude");

    // This unit on 20 m: 7.2 W for full-scale samples, where the first build took 5.
    Bench b;
    b.hl2.full_scale_watts = 7.2f;
    Hl2TxLevelRead read = Hl2TxLevelRead::NotRead;
    const float first = transmit_at(&b, &levels, 5, 5000, &read);
    expect(read == Hl2TxLevelRead::Held && first > 4.3f && first < 4.7f,
           "the first transmission at 5 W reads under it, 4.5 W: it started from more full scale than the unit has");
    const float second = transmit_at(&b, &levels, 5, 5000);
    const float third = transmit_at(&b, &levels, 5, 5000);
    expect(fabsf(second - 5.0f) < 0.1f && fabsf(third - 5.0f) < 0.1f, "the second is on it, 5.0 W where it used to read 7.2, and the third stays");

    // The amplifier's gain rises with drive, so what one level learned is not right for another: each keeps its own.
    b.hl2.droop = 0.35f;
    const float low_first = transmit_at(&b, &levels, 5, 100);
    expect(low_first < 0.1f && low_first > 0.04f, "a new level on the same band starts low again, not from the 5 W level's reading");
    transmit_at(&b, &levels, 5, 100);
    const float low_third = transmit_at(&b, &levels, 5, 100);
    expect(fabsf(low_third - 0.1f) < 0.004f, "and is on 0.1 W by its third, on an amplifier with a third less gain down there");
    b.hl2.droop = 0.0f;
    expect(fabsf(transmit_at(&b, &levels, 5, 5000) - 5.0f) < 0.1f, "back at 5 W, the first transmission is on it: that level was kept");
    const float other_band = transmit_at(&b, &levels, 3, 5000);
    expect(other_band > 4.3f && other_band < 4.7f, "another band starts over");

    // A band this unit is weak on: full scale is all there is.
    Bench weak;
    weak.hl2.full_scale_watts = 4.0f;
    float sent_at = 0.0f;
    transmit_at(&weak, &levels, 9, 5000);
    const float most = transmit_at(&weak, &levels, 9, 5000, &read, &sent_at);
    expect(sent_at == 1.0f && read == Hl2TxLevelRead::Held && fabsf(most - 4.0f) < 0.1f,
           "asked for 5 W where full scale is 4, it sends full scale and no more, and reads 4 W");
    expect(fabsf(transmit_at(&weak, &levels, 9, 1000) - 0.5f) < 0.03f && fabsf(transmit_at(&weak, &levels, 9, 1000) - 1.0f) < 0.03f,
           "and 1 W there is held like any other level");

    // A meter that reads a fifth of the truth: followed, the amplitude would more than double.
    Bench dead;
    dead.hl2.full_scale_watts = 1.4f;
    transmit_at(&dead, &levels, 1, 1000, &read);
    expect(read == Hl2TxLevelRead::ReadsLow, "a reading under 3 W of full scale is reported as reading low");
    transmit_at(&dead, &levels, 1, 1000, &read, &sent_at);
    expect(read == Hl2TxLevelRead::ReadsLow && fabsf(sent_at - sqrtf(1.0f / 3.0f)) < 1e-3f,
           "and the amplitude stops where 3 W of full scale would give the level: it is not driven up after the meter");
    // What it read is kept for the operator, and said of that band at that level and no other.
    const int low_read = hl2_tx_level_low(&levels, 1, 1000);
    expect(low_read > 440 && low_read < 490, "what it last read, 0.47 W for the 1 W asked, is kept to tell the operator");
    expect(hl2_tx_level_low(&levels, 1, 2000) == 0 && hl2_tx_level_low(&levels, 5, 5000) == 0 && hl2_tx_level_low(&levels, 9, 5000) == 0 &&
               hl2_tx_level_low(&levels, -1, 1000) == 0 && hl2_tx_level_low(&levels, 1, 0) == 0,
           "nothing is said of a level not yet sent there, of one that reads as it should, of a band at full scale, or of no band or level");
    transmit_at(&b, &levels, 5, 5000, &read);
    expect(read == Hl2TxLevelRead::Held && hl2_tx_level_low(&levels, 1, 1000) == low_read, "a good reading on another band leaves it standing");
    transmit_at(&dead, &levels, 2, 500, &read);
    expect(read == Hl2TxLevelRead::ReadsLow && hl2_tx_level_low(&levels, 2, 500) > 0 && hl2_tx_level_low(&levels, 1, 1000) == 0,
           "one is kept, the last: a low reading elsewhere takes its place, and the first says so again when it next transmits");
    transmit_at(&dead, &levels, 1, 1000, &read);
    expect(read == Hl2TxLevelRead::ReadsLow && hl2_tx_level_low(&levels, 1, 1000) > 0, "as it does");
    dead.hl2.full_scale_watts = 7.2f;
    transmit_at(&dead, &levels, 1, 1000, &read);
    expect(read == Hl2TxLevelRead::Held && hl2_tx_level_low(&levels, 1, 1000) == 0, "and it is taken back by a transmission there that reads as it should");

    // What ended on a fault, or was too short to read, teaches nothing.
    Bench bad;
    bad.hl2.full_scale_watts = 7.2f;
    Hl2TxLevels fresh;
    hl2_tx_levels_init(&fresh);
    bad.hl2.gamma = 0.6f;
    transmit_at(&bad, &fresh, 5, 2000, &read);
    expect(read == Hl2TxLevelRead::NotRead && bad.tx.report.fault == Hl2TxFault::Swr &&
               fabsf(hl2_tx_level_amplitude(&fresh, 5, 2000) - 0.5f) < 1e-6f,
           "a transmission the SWR latch ended is not a reading of the level");
    hl2_tx_clear_latches(&bad.tx);
    bad.hl2.gamma = 0.0f;
    Hl2TxRequest r = ft8_at(bad.hl2.now + ticks_of_ms(500));
    r.amplitude = hl2_tx_level_amplitude(&fresh, 5, 2000);
    hl2_tx_begin(&bad.tx, r, bad.hl2.telemetry(), us_of(bad.hl2.now));
    bad.run(ticks_of_ms(1000));
    hl2_tx_stop(&bad.tx);
    bad.run_until_idle();
    expect(hl2_tx_level_note(&fresh, 5, 2000, r.amplitude, bad.tx.report) == Hl2TxLevelRead::NotRead &&
               bad.tx.report.power_readings > 0 && bad.tx.report.power_readings < kHl2TxLevelMinReadings,
           "nor is one stopped half a second into its tones: under a second of carrier");

    // Eight levels a band are kept; a ninth takes the place of the oldest.
    Hl2TxReport whole{};
    whole.power_readings = 4000;
    whole.forward_code = 2012.33f;  // 1.81 W
    for (int k = 1; k <= kHl2TxLevelsKept + 1; ++k) {
        hl2_tx_level_note(&fresh, 2, 100 * k, 0.5f, whole);  // 7.25 W of full scale
    }
    const float kept = sqrtf(900.0f / 7248.0f), forgotten = sqrtf(100.0f / 8000.0f);
    expect(fabsf(hl2_tx_level_amplitude(&fresh, 2, 900) - kept) < 1e-3f && fabsf(hl2_tx_level_amplitude(&fresh, 2, 100) - forgotten) < 1e-6f &&
               fabsf(hl2_tx_level_amplitude(&fresh, 2, 200) - sqrtf(200.0f / 7248.0f)) < 1e-3f,
           "the ninth level is kept, the first is forgotten and starts over, the second is still there");
    hl2_tx_levels_init(&fresh);
    expect(fabsf(hl2_tx_level_amplitude(&fresh, 2, 900) - sqrtf(900.0f / 8000.0f)) < 1e-6f, "and a new stream forgets them all");
}

// What a transmission reports of its power is the mean over its steady carrier (hl2_tx.h, kHl2TxPowerSettleMs).
void test_power_report()
{
    Bench b;
    b.hl2.gamma = 0.2f;
    hl2_tx_begin(&b.tx, ft8_at(ticks_of_ms(500)), b.hl2.telemetry(), 0);
    b.run(ticks_of_ms(500 + kHl2TxPowerSettleMs - 10));
    float w = 0.0f, swr = 0.0f;
    expect(b.tx.report.power_readings == 0 && !hl2_tx_power_swr(&b.tx, &w, &swr),
           "nothing is read while the carrier comes up: no power for the first 50 ms of the tones");
    b.run(ticks_of_ms(3000));
    b.hl2.forward_word = 4095;  // one bad reading, as this unit gives just after keying
    b.hl2.clipping = true;      // and the receiver overloaded by its own transmitter for as long
    b.run(ticks_of_ms(10));
    b.hl2.forward_word = 0;
    b.hl2.clipping = false;
    expect(hl2_tx_power_swr(&b.tx, &w, &swr) && fabsf(w - 5.0f) < 0.05f && fabsf(swr - 1.5f) < 0.03f,
           "during the transmission the readout is a mean, of the last quarter second that is whole");
    expect(fabsf(hl2_power_watts(b.tx.report.forward_code) - 5.0f) < 0.05f,
           "and 10 ms of a full-scale word hardly moves the mean over the whole carrier");
    b.run_until_idle();
    const Hl2TxReport& r = b.tx.report;
    const uint32_t steady = static_cast<uint32_t>((79 * 7680 - ticks_of_ms(kHl2TxLatencyMs + kHl2TxPowerSettleMs)) / kPacket);
    expect(r.fault == Hl2TxFault::None && r.power_readings > steady - 8 && r.power_readings < steady + 8,
           "it is taken until the last tone is handed over: none of the tail or of the unkeyed radio after it");
    expect(fabsf(hl2_power_watts(r.forward_code) - 5.0f) < 0.05f && fabsf(hl2_swr(r.forward_code, r.reverse_code) - 1.5f) < 0.03f &&
               !r.power_words_swapped,
           "so a whole transmission reports the carrier's own power: 5.0 W at SWR 1.5");
    expect(fabsf(hl2_pa_current_a(r.current_code) - 0.5f * sqrtf(5.0f)) < 0.01f, "and the current the PA drew for it, 1.12 A");
    expect(r.clipped_packets >= 3 && r.clipped_packets <= 5, "and counts the packets in which the ADC said it clipped: 10 ms of them");

    Bench cut;  // stopped by the operator: the ramp down is not in the mean either
    hl2_tx_begin(&cut.tx, ft8_at(ticks_of_ms(500)), cut.hl2.telemetry(), 0);
    cut.run(ticks_of_ms(2000));
    hl2_tx_stop(&cut.tx);
    cut.run_until_idle();
    expect(cut.tx.report.power_readings > 500 && fabsf(hl2_power_watts(cut.tx.report.forward_code) - 5.0f) < 0.05f,
           "one stopped early reports what it read up to the stop");
}

Hl2TxRequest carrier_at(int64_t first_tone_tick, float amplitude)
{
    Hl2TxRequest r{};
    r.symbols = kHl2TxCarrierSymbols;
    r.n_symbols = kGfskTxMaxSymbols;
    r.base_hz = 1500.0f;
    r.samples_per_symbol = kHl2TxCarrierSamplesPerSymbol;
    r.bt = kGfskTxBtFt8;
    r.first_tone_us = us_of(first_tone_tick);
    r.amplitude = amplitude;
    r.milliwatts = 500;
    return r;
}

// Tune's carrier: one tone until it is taken off, under everything that guards a message (hl2_tx.h).
void test_carrier()
{
    Bench b;
    b.hl2.gamma = 0.4f;  // SWR 2.33: under the latch
    expect(hl2_tx_begin(&b.tx, carrier_at(ticks_of_ms(100), 0.25f), b.hl2.telemetry(), 0) == Hl2TxFault::None,
           "a carrier is a transmission the session takes");
    b.run(ticks_of_ms(5000));
    // One tone: every sample the same size once the ramp is over, and each a 1500 Hz step on from the last,
    // across the symbols it is made of as within them. Q is the other way round, so the turn is negative.
    const std::vector<Sample>& p = b.hl2.played;
    const int64_t ramp = kHl2TxCarrierSamplesPerSymbol / 8;
    const float step = -2.0f * 3.14159265f * 1500.0f / kRate;
    bool steady = p.size() > 4 * kHl2TxCarrierSamplesPerSymbol, started = false;
    int64_t first = 0;
    for (size_t k = 1; k < p.size(); ++k) {
        if (!started) {
            started = p[k].i != 0 || p[k].q != 0;
            first = static_cast<int64_t>(k);
            continue;
        }
        if (static_cast<int64_t>(k) < first + ramp + 2) {
            continue;
        }
        const float size = hypotf(p[k].i, p[k].q);
        float turn = atan2f(p[k].q, p[k].i) - atan2f(p[k - 1].q, p[k - 1].i);
        turn += turn > 3.14159265f ? -2.0f * 3.14159265f : turn < -3.14159265f ? 2.0f * 3.14159265f : 0.0f;
        steady = steady && fabsf(size - 0.25f * 32767.0f) < 2.0f && fabsf(turn - step) < 2e-3f;
    }
    expect(steady, "it is one tone at one size, 1500 Hz above the dial, through every symbol it is made of");
    expect(b.tx.state == Hl2TxState::Keyed && b.hl2.on() && b.tx.report.fault == Hl2TxFault::None,
           "and it stays up: the radio is keyed five seconds on");

    // What is shown follows the antenna, as a tuner is adjusted; what the transmission reports is still its mean.
    float w = 0.0f, swr = 0.0f;
    expect(hl2_tx_power_swr(&b.tx, &w, &swr) && fabsf(swr - 2.33f) < 0.05f, "the readout is the antenna's SWR, 2.33");
    b.hl2.gamma = 0.05f;  // the tuner finds it: SWR 1.1
    b.run(ticks_of_ms(600));
    expect(hl2_tx_power_swr(&b.tx, &w, &swr) && fabsf(swr - 1.105f) < 0.03f && fabsf(w - 5.0f * 0.25f * 0.25f) < 0.02f,
           "0.6 s after the antenna is matched the readout says so: SWR 1.1, at the carrier's 0.31 W");
    expect(hl2_swr(b.tx.report.forward_code, b.tx.report.reverse_code) > 1.9f,
           "while the mean over the whole carrier is still most of the way back at 2.33");

    hl2_tx_stop(&b.tx);
    b.run_until_idle();
    expect(b.tx.report.fault == Hl2TxFault::None && b.tx.report.stopped && b.hl2.off_at.size() == 1 &&
               b.hl2.played.back().i == 0 && b.hl2.played.back().q == 0,
           "taken off, it ramps down and the radio unkeys on silence");
    expect(hl2_tx_power_swr(&b.tx, &w, &swr) && fabsf(swr - 1.105f) < 0.03f, "and the readout stays what it last read");
    hl2_tx_begin(&b.tx, carrier_at(b.hl2.now + ticks_of_ms(100), 0.25f), b.hl2.telemetry(), us_of(b.hl2.now));
    expect(!hl2_tx_power_swr(&b.tx, &w, &swr), "until the next transmission begins, which has read nothing yet");
    b.hl2.gamma = 0.3f;  // SWR 1.86
    b.run(ticks_of_ms(100 + kHl2TxPowerSettleMs + 60));
    expect(b.tx.report.power_readings > 0 && b.tx.report.power_readings < kHl2TxRecentReadings &&
               hl2_tx_power_swr(&b.tx, &w, &swr) && fabsf(swr - 1.857f) < 0.05f,
           "and whose first readings are its own, not the last transmission's quarter second");
    hl2_tx_stop(&b.tx);
    b.run_until_idle();

    Bench bad;  // into a bad antenna, the standing-wave latch ends a carrier as it ends a message
    bad.hl2.gamma = 0.6f;
    hl2_tx_begin(&bad.tx, carrier_at(ticks_of_ms(100), 0.4f), bad.hl2.telemetry(), 0);
    bad.run(ticks_of_ms(2000));
    bad.run_until_idle();
    expect(bad.tx.swr_latched && bad.tx.report.fault == Hl2TxFault::Swr && bad.hl2.off_at.size() == 1 &&
               bad.hl2.off_at[0] < ticks_of_ms(100 + 40 + kHl2TxSwrTripMs + 100),
           "SWR 4 latches a carrier within a quarter second of its RF");

    Bench dead;  // and one that reads no forward power sets the forward latch
    dead.hl2.full_scale_watts = 0.0f;
    hl2_tx_begin(&dead.tx, carrier_at(ticks_of_ms(100), 0.25f), dead.hl2.telemetry(), 0);
    dead.run(ticks_of_ms(2000));
    dead.run_until_idle();
    expect(dead.tx.forward_latched && dead.tx.report.fault == Hl2TxFault::NoForward, "no forward power latches a carrier too");

    Bench left;  // left alone it ends by itself, after longer than anything lets a carrier stand
    hl2_tx_begin(&left.tx, carrier_at(ticks_of_ms(100), 0.25f), left.hl2.telemetry(), 0);
    left.run_until_idle(40 * kRate);
    expect(left.tx.state == Hl2TxState::Idle && !left.tx.report.stopped && left.tx.report.fault == Hl2TxFault::None &&
               left.tx.report.tone_samples == static_cast<uint32_t>(kGfskTxMaxSymbols) * kHl2TxCarrierSamplesPerSymbol &&
               kHl2TxCarrierMs == 31500 && left.hl2.off_at.size() == 1 && left.hl2.off_at[0] > ticks_of_ms(31500),
           "31.5 s of carrier, then the radio unkeys: nothing holds it keyed for ever");
}

// An SWR sweep's carrier (hl2_tx.h, kHl2TxSweepSymbols): the latches are not set by it, and nothing else is spared.
Hl2TxRequest sweep_at(int64_t first_tone_tick, float amplitude)
{
    Hl2TxRequest r = carrier_at(first_tone_tick, amplitude);
    r.sweep = true;
    return r;
}

void test_sweep_carrier()
{
    Bench b;
    b.hl2.gamma = 0.6f;  // SWR 4: over the latch
    expect(hl2_tx_begin(&b.tx, sweep_at(ticks_of_ms(100), 0.3f), b.hl2.telemetry(), 0) == Hl2TxFault::None,
           "a sweep's carrier is taken");
    b.run(ticks_of_ms(700));
    float w = 0.0f, swr = 0.0f;
    expect(b.tx.state == Hl2TxState::Keyed && b.hl2.on() && !b.tx.swr_latched && b.tx.report.fault == Hl2TxFault::None,
           "into SWR 4 it is still keyed 0.6 s on, and the latch is not set");
    expect(hl2_tx_sweep_point_swr(&b.tx, &w, &swr) && fabsf(swr - 4.0f) < 0.1f, "and it reads the antenna: SWR 4");
    // A new point: no reading until the meter has settled on it, then that point's alone.
    b.hl2.gamma = 0.2f;  // SWR 1.5 where the carrier now is
    hl2_tx_sweep_point(&b.tx, us_of(b.hl2.now));
    expect(!hl2_tx_sweep_point_swr(&b.tx, &w, &swr), "a point just begun has no reading");
    b.run(ticks_of_ms(120));
    expect(!hl2_tx_sweep_point_swr(&b.tx, &w, &swr), "nor 120 ms on, while the meter settles");
    b.run(ticks_of_ms(130));
    expect(hl2_tx_sweep_point_swr(&b.tx, &w, &swr) && fabsf(swr - 1.5f) < 0.05f,
           "a quarter second on it reads the new point alone: SWR 1.5, with none of the old 4 in it");
    // Held for as long as points are begun, past the 1.5 s it is held for without one.
    for (int i = 0; i < 4; ++i) {
        b.run(ticks_of_ms(1000));
        hl2_tx_sweep_point(&b.tx, us_of(b.hl2.now));
    }
    expect(b.tx.state == Hl2TxState::Keyed && b.hl2.on(), "with a point begun every second it is still keyed 4 s later");
    const int64_t last_point = b.hl2.now;
    b.run_until_idle(3 * kRate);
    expect(b.tx.state == Hl2TxState::Idle && b.tx.report.stopped && b.tx.report.fault == Hl2TxFault::None &&
               !b.tx.swr_latched && !b.tx.forward_latched && b.hl2.off_at.size() == 1 &&
               b.hl2.off_at[0] > last_point + ticks_of_ms(1400) && b.hl2.off_at[0] < last_point + ticks_of_ms(1500 + 200),
           "left alone it is taken off 1.5 s after its last point, with neither latch set");
    b.hl2.gamma = 0.6f;
    hl2_tx_begin(&b.tx, carrier_at(b.hl2.now + ticks_of_ms(100), 0.3f), b.hl2.telemetry(), us_of(b.hl2.now));
    b.run_until_idle();
    expect(b.tx.swr_latched && b.tx.report.fault == Hl2TxFault::Swr, "Tune there, straight after, sets the latch as before");
    expect(hl2_tx_begin(&b.tx, sweep_at(b.hl2.now + ticks_of_ms(100), 0.3f), b.hl2.telemetry(), us_of(b.hl2.now)) ==
               Hl2TxFault::SwrLatched,
           "and a latch that is set refuses a sweep's carrier like any other");

    Bench dead;  // a meter that reads nothing: no forward latch from a sweep, and no reading
    dead.hl2.full_scale_watts = 0.0f;
    hl2_tx_begin(&dead.tx, sweep_at(ticks_of_ms(100), 0.3f), dead.hl2.telemetry(), 0);
    dead.run(ticks_of_ms(900));
    expect(dead.tx.state == Hl2TxState::Keyed && !dead.tx.forward_latched && !hl2_tx_sweep_point_swr(&dead.tx, &w, &swr),
           "no forward power: no reading, and the forward latch is not set");
    dead.run_until_idle(3 * kRate);
    expect(!dead.tx.forward_latched && dead.tx.report.fault == Hl2TxFault::None, "nor by its end");

    Bench hot;  // heat ends it as it ends any carrier
    hl2_tx_begin(&hot.tx, sweep_at(ticks_of_ms(100), 0.3f), hot.hl2.telemetry(), 0);
    hot.run(ticks_of_ms(400));
    hot.hl2.temperature_c = 52.0f;
    hot.run_until_idle();
    expect(hot.tx.report.fault == Hl2TxFault::Temperature, "over 50 C ends a sweep's carrier");
    hot.hl2.temperature_c = 40.0f;
    hot.hl2.gamma = 0.05f;
    hl2_tx_begin(&hot.tx, sweep_at(hot.hl2.now + ticks_of_ms(100), 0.3f), hot.hl2.telemetry(), us_of(hot.hl2.now));
    hot.run(ticks_of_ms(400));
    hl2_tx_stop(&hot.tx);
    hot.run_until_idle();
    expect(hot.tx.report.stopped && hot.hl2.off_at.size() == 2, "and a stop takes it off");
}

void test_stop()
{
    Bench armed;
    hl2_tx_begin(&armed.tx, ft8_at(ticks_of_ms(500)), armed.hl2.telemetry(), 0);
    armed.run(ticks_of_ms(200));
    hl2_tx_stop(&armed.tx);
    armed.run(ticks_of_ms(2000));
    expect(armed.keyed_packets == 0 && armed.hl2.on_at.empty() && armed.tx.state == Hl2TxState::Idle,
           "stopped before it keyed, a transmission never keys");

    Bench b;
    hl2_tx_begin(&b.tx, ft8_at(ticks_of_ms(500)), b.hl2.telemetry(), 0);
    b.run(ticks_of_ms(4000));
    const int64_t at = b.hl2.now;
    hl2_tx_stop(&b.tx);
    hl2_tx_stop(&b.tx);
    b.run_until_idle();
    expect(b.tx.report.fault == Hl2TxFault::None && b.tx.report.stopped && b.tx.report.tone_samples < 79u * 7680u,
           "stopped mid-transmission, it ends early, by request and not by fault");
    expect(b.keyed_packets > 0 && b.last_keyed_at <= at + ticks_of_ms(kHl2TxStopRampMs) + kHl2TxTailSamples + 2 * kPacket,
           "the last keyed packet a ramp and a tail later");
    expect(b.hl2.off_at.size() == 1 && b.hl2.off_at[0] < at + ticks_of_ms(80) && !b.hl2.played.empty() &&
               b.hl2.played.back().i == 0 && b.hl2.played.back().q == 0,
           "and the radio unkeyed 80 ms after the stop, on silence");

    Bench lead;  // stopped while keyed and still silent, before the first tone sample
    hl2_tx_begin(&lead.tx, ft8_at(ticks_of_ms(500)), lead.hl2.telemetry(), 0);
    lead.run(ticks_of_ms(450));
    expect(lead.keyed_packets > 0 && lead.tx.report.tone_samples == 0, "keyed, in the silence before the first tone");
    hl2_tx_stop(&lead.tx);
    lead.run_until_idle();
    bool silent = true;
    for (const Sample& p : lead.hl2.played) {
        silent = silent && p.i == 0 && p.q == 0;
    }
    expect(silent && lead.tx.report.tone_samples == 0 && lead.tx.report.stopped && lead.hl2.off_at.size() == 1,
           "stopped there, it sends no tone at all, not even a ramp: the radio keyed, stayed silent and unkeyed");

    Bench done;
    hl2_tx_begin(&done.tx, ft8_at(ticks_of_ms(500)), done.hl2.telemetry(), 0);
    done.run(ticks_of_ms(500 - kHl2TxLatencyMs) + 79 * 7680 + kPacket);  // every tone handed over, the tail under way
    hl2_tx_stop(&done.tx);
    done.run_until_idle();
    expect(!done.tx.report.stopped && done.tx.report.tone_samples == 79u * 7680u,
           "a stop after the last tone was handed over cuts nothing short");

    Bench lost;
    hl2_tx_begin(&lost.tx, ft8_at(ticks_of_ms(500)), lost.hl2.telemetry(), 0);
    lost.run(ticks_of_ms(3000));
    hl2_tx_stream_lost(&lost.tx);
    expect(lost.tx.state == Hl2TxState::Idle && lost.tx.report.fault == Hl2TxFault::Stream, "a lost stream ends it at once");
    hl2_tx_stream_lost(&lost.tx);
    hl2_tx_stop(&lost.tx);
    expect(lost.tx.report.fault == Hl2TxFault::Stream, "and an idle session ignores a stop");

    // The low-pass built for it: asked only when it is due to key, and then it keys or never does.
    Bench filt;
    int16_t iq[2 * HL2_TX_SAMPLES_PER_PACKET] = {};
    hl2_tx_begin(&filt.tx, ft8_at(ticks_of_ms(500)), filt.hl2.telemetry(), 0);
    const int64_t due_us = filt.tx.first_tone_us - kHl2TxLatencyMs * 1000 - filt.tx.lead_in_us;
    expect(!hl2_tx_packet(&filt.tx, due_us - 1000, filt.hl2.telemetry(), iq, false) && filt.tx.state == Hl2TxState::Armed,
           "an armed transmission is not asked about its low-pass before it is due to key");
    expect(!hl2_tx_packet(&filt.tx, due_us, filt.hl2.telemetry(), iq, false) && filt.tx.state == Hl2TxState::Idle &&
               filt.tx.report.fault == Hl2TxFault::Filter && filt.tx.report.keyed_packets == 0,
           "due to key with its low-pass not in line, it never keys");
    Bench filt2;
    hl2_tx_begin(&filt2.tx, ft8_at(ticks_of_ms(500)), filt2.hl2.telemetry(), 0);
    expect(hl2_tx_packet(&filt2.tx, due_us, filt2.hl2.telemetry(), iq, true) && filt2.tx.state == Hl2TxState::Keyed,
           "with it in line it keys");
    expect(hl2_tx_packet(&filt2.tx, due_us + 2625, filt2.hl2.telemetry(), iq, false) && filt2.tx.state == Hl2TxState::Keyed,
           "and once keyed it is not asked again");
}

void test_registers()
{
    Hl2TxRegisters r{};
    expect(hl2_config_register(Hl2RxRate::Rate48k, 1, &r.config, 0x04) && hl2_lna_register(20, &r.lna) &&
               hl2_nco_register(0, 7074000, &r.rx_nco) && hl2_tx_nco_register(7074000, &r.tx_nco) &&
               hl2_tx_drive_register(0, &r.drive) && hl2_tx_buffer_register(kHl2TxLatencyMs, kHl2TxHangMs, &r.buffer) &&
               hl2_tx_lna_register(kHl2TxReceiveGainDb, &r.tx_lna) && r.tx_lna.value == 0xC000,
           "the registers of a station that transmits: the buffer at this file's latency and hang, the keyed gain at its least");
    unsigned seen = 0;
    bool encodes = true;
    int16_t iq[2 * kPacket] = {};
    uint8_t pkt[HL2_PACKET_LEN];
    for (uint32_t seq = 100; seq < 105; ++seq) {
        Hl2Register first{}, second{};
        hl2_tx_register_pair(r, seq, &first, &second);
        seen |= 1u << (first.address == 0x00 ? 0 : first.address == 0x0a ? 1 : first.address == 0x09 ? 2 : first.address == 0x17 ? 3 :
                       first.address == 0x0e ? 6 : 7);
        seen |= 1u << (second.address == 0x02 ? 4 : second.address == 0x01 ? 5 : 7);
        encodes = encodes && hl2_encode_tx_packet(seq, first, second, iq, pkt, sizeof pkt) == HL2_PACKET_LEN &&
                  hl2_encode_tx_packet(seq, first, second, nullptr, pkt, sizeof pkt) == HL2_PACKET_LEN;
    }
    expect(seen == 0x7F, "any five packets carry config, LNA, drive, buffer, the keyed gain and both NCOs, and nothing else");
    expect(encodes, "and each pair encodes, keyed or not");

    // Receivers past the first: their NCOs take turns with the first's and the transmitter's, and with none the
    // turn is the two it was.
    Hl2TxRegisters two = r;
    two.more = 1;
    expect(hl2_nco_register(1, 3573000, &two.more_nco[0]), "a second receiver's NCO");
    unsigned turns = 0;
    bool same = true, two_encode = true;
    for (uint32_t seq = 200; seq < 215; ++seq) {
        Hl2Register first{}, second{}, first1{}, second1{};
        hl2_tx_register_pair(two, seq, &first, &second);
        hl2_tx_register_pair(r, seq, &first1, &second1);
        turns |= 1u << (second.address == two.rx_nco.address ? 0 : second.address == two.tx_nco.address ? 1 :
                        second.address == two.more_nco[0].address && second.value == two.more_nco[0].value ? 2 : 3);
        same = same && first.address == first1.address && first.value == first1.value &&
               second1.address == ((seq & 1u) ? r.tx_nco.address : r.rx_nco.address);
        two_encode = two_encode && hl2_encode_tx_packet(seq, first, second, iq, pkt, sizeof pkt) == HL2_PACKET_LEN;
    }
    expect(turns == 0x7, "two receivers: both receive NCOs and the transmit NCO take turns, and nothing else");
    expect(same, "the first register's turn is unchanged, and one receiver's second is as it was");
    expect(two_encode, "and each pair encodes");
}

// The pacer: a transmit packet for each 126 samples received a receiver, so the HL2's FIFO, which empties at
// 48 kHz, keeps its depth whatever the receive packets hold.
static void test_packets_due()
{
    // One receiver: one down for each one up, and each one made up, nothing carried.
    int carried = 0;
    expect(hl2_tx_packets_due(&carried, 1, 1) == 1 && carried == 0, "one receiver: a packet down for a packet up");
    expect(hl2_tx_packets_due(&carried, 1, 17) == 17 && carried == 0, "one receiver: one down for each made up");
    // Two to four receivers hold 72, 50 and 38 samples a packet: over a second of each stream, as many transmit
    // packets as 48,000 samples fill, and never two for one receive packet.
    for (int receivers = 2; receivers <= 4; ++receivers) {
        const int per_packet = 2 * hl2_samples_per_frame(receivers);
        const int rx_packets = 48000 / per_packet;
        int sent = 0, most = 0;
        carried = 0;
        for (int i = 0; i < rx_packets; ++i) {
            const int due = hl2_tx_packets_due(&carried, receivers, 1);
            sent += due;
            most = due > most ? due : most;
        }
        expect(sent == rx_packets * per_packet / 126, "several receivers: a packet down for each 126 samples up");
        expect(most == 1 && carried < 126, "several receivers: at most one down for one up, the rest carried");
    }
    // A gap of 16 packets on two receivers is 1,152 samples made up at once: nine packets, 18 samples carried.
    carried = 0;
    expect(hl2_tx_packets_due(&carried, 2, 16) == 9 && carried == 18, "two receivers: a gap made up by its samples");
    // No such stream: nothing is due and nothing changes.
    carried = 5;
    expect(hl2_tx_packets_due(&carried, 0, 3) == 0 && carried == 5, "no receivers: nothing due");
}

}  // namespace

int main()
{
    test_packets_due();
    test_clean_transmission();
    test_lead_in();
    test_begun_late();
    test_stalled_writer();
    test_fifo_dry();
    test_swr_latch();
    test_forward_latch();
    test_radio_refuses();
    test_levels();
    test_level_hold();
    test_power_report();
    test_carrier();
    test_sweep_carrier();
    test_stop();
    test_registers();
    if (g_fails) {
        fprintf(stderr, "test_hl2_tx: %d failure(s)\n", g_fails);
        return 1;
    }
    printf("test_hl2_tx: ok\n");
    return 0;
}
