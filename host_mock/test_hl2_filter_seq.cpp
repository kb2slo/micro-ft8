// hl2_filter_seq: moving the N2ADR's low-pass for one transmission and back (components/hl2_tx/include/
// hl2_filter_seq.h), against a model of the gateware's second I2C bus and the board's MCP23008.
//
// The model is written from the same reading of the gateware (i2c_bus2.v at 883a338) as the code: a filter byte
// that differs from the last one written is written if the bus is free and missed if not; a read that finds the
// bus busy is answered with its own bytes; one answer is held at a time. So this holds the sequence to its rules
// (no key before the relays read back right, no relay moved while keyed or held, one read out at a time, no read
// in a write's packet or the next), and says nothing of the radio: none of this has run on one.

#include <cstdio>

#include "hl2_filter_seq.h"
#include "station_channel.h"
#include "tx_timing.h"

static int g_fails = 0;

static void expect(bool ok, const char* msg)
{
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

namespace {

constexpr int kRate = 667;       // packets a second with two receivers
constexpr uint8_t kRest = 0x48;  // 30 m's low-pass and the high-pass: receive's byte with 40 m and 30 m on
constexpr uint8_t kTx = 0x44;    // 40 m's

struct Bus {
    uint8_t written = kRest;  // the gateware's own record of the byte it last wrote
    uint8_t latch = kRest;    // the chip's
    uint8_t pins = kRest;
    int busy = 0;             // packets the bus is still busy for
    int answer_in = -1;       // packets until the answer held goes upstream; -1 with none
    Hl2Status answer{};
    // Faults.
    int busy_per_write = 1;   // a write keeps the bus busy for this many packets after its own
    int miss_writes = 0;      // this many writes find the bus busy
    bool no_chip = false;     // nothing acknowledges: every read is 0xFF
    bool stuck_pins = false;  // the latch takes the byte and the pins do not follow
    int lose_answers = 0;     // this many answers never arrive
    int answer_delay = 3;     // packets from a read to its answer
    // What the test checks.
    int writes = 0;
    int reads = 0;
    bool two_out = false;      // a read was sent while one was outstanding
    bool read_on_write = false;  // a read came in a changed byte's packet or the one after
    int since_change = 100;
};

struct Rig {
    Hl2FilterSeq seq{};
    Bus bus;
    bool keyed = false;
    int since_unkey = 100000;
    bool moved_hot = false;   // the byte sent changed while keyed, or inside the hold
    uint8_t last_sent = kRest;
    int out = 0;              // reads the sequence has out, by the model's count

    Rig() { hl2_filter_seq_init(&seq, kRest, kRate); }

    void packet()
    {
        const Hl2FilterPacket p = hl2_filter_seq_packet(&seq);
        expect(!(p.config && p.read), "a packet carries the byte or the read, never both");
        if (p.n2adr != last_sent) {
            const int hold = (kHl2FilterHoldMs * kRate + 999) / 1000;
            // since_unkey counts the packets sent since the last keyed one, this one not yet among them.
            if (keyed || since_unkey < hold) {
                moved_hot = true;
            }
            last_sent = p.n2adr;
        }
        ++since_unkey;
        ++bus.since_change;
        if (bus.busy > 0) {
            --bus.busy;
        }
        // Register 0x00 goes in every fourth packet whatever the sequence asks, as the transport's rotation sends it.
        static int rotation = 0;
        const bool config = p.config || (++rotation % 4 == 0 && !p.read);
        if (config && p.n2adr != bus.written) {
            bus.since_change = 0;
            if (bus.miss_writes > 0) {
                --bus.miss_writes;  // the bus was busy: missed, and tried again at the next register 0x00
            } else {
                bus.written = p.n2adr;
                bus.latch = p.n2adr;
                if (!bus.stuck_pins) {
                    bus.pins = p.n2adr;
                }
                bus.busy = bus.busy_per_write + 1;
                ++bus.writes;
            }
        }
        if (p.read) {
            ++bus.reads;
            if (bus.since_change < kHl2FilterReadGapPackets) {
                bus.read_on_write = true;
            }
            if (bus.answer_in >= 0) {
                bus.two_out = true;
            }
            Hl2Status s{};
            s.command_response = true;
            s.address = 0x3d;
            if (bus.busy > 0) {
                s.data[0] = 0x07;  // dropped: the request's own bytes
                s.data[1] = 0x20;
                s.data[2] = 0x09;
                s.data[3] = 0x00;
            } else if (bus.no_chip) {
                s.data[0] = s.data[1] = s.data[2] = s.data[3] = 0xFF;
            } else {
                s.data[2] = bus.latch;
                s.data[3] = bus.pins;
            }
            if (bus.lose_answers > 0) {
                --bus.lose_answers;
            } else {
                bus.answer = s;
                bus.answer_in = bus.answer_delay;
            }
        }
        // Upstream: a status word each packet, and the answer when it is due.
        Hl2Status word{};
        hl2_filter_seq_status(&seq, word);
        if (bus.answer_in >= 0 && bus.answer_in-- == 0) {
            hl2_filter_seq_status(&seq, bus.answer);
        }
    }

    // Packets until `done`, at most `most`. Returns how many, or -1.
    template <typename F> int run_until(F done, int most)
    {
        for (int n = 0; n < most; ++n) {
            if (done()) {
                return n;
            }
            packet();
        }
        return done() ? most : -1;
    }

    void key(int packets)
    {
        keyed = true;
        for (int n = 0; n < packets; ++n) {
            packet();
        }
        keyed = false;
        since_unkey = 0;
        hl2_filter_seq_end(&seq);
    }
};

int ms(int packets)
{
    return packets * 1000 / kRate;
}

}  // namespace

// The whole sequence with nothing wrong.
static void test_clean()
{
    Rig r;
    expect(hl2_filter_seq_in_line(&r.seq) == kRest, "idle: receive's byte is in line");
    expect(hl2_filter_seq_begin(&r.seq, kTx, 400), "a transmission on the lower band begins the sequence");
    expect(!hl2_filter_seq_ready(&r.seq) && hl2_filter_seq_in_line(&r.seq) == 0, "not ready, and nothing in line, while it moves");
    expect(!hl2_filter_seq_begin(&r.seq, kTx, 400), "a second begin is refused");
    expect(!hl2_filter_seq_set_rest(&r.seq, 0x50), "and so is a change of receive's byte");
    const int n = r.run_until([&] { return hl2_filter_seq_ready(&r.seq); }, 400);
    expect(n > 0, "it becomes ready");
    expect(r.bus.pins == kTx, "with the transmission's low-pass on the pins");
    expect(ms(n) >= kHl2FilterSettleMs && ms(n) < 60, "after the settle time, well inside the deadline");
    expect(hl2_filter_seq_in_line(&r.seq) == kTx, "ready: the transmission's byte is in line");
    expect(r.seq.report.reads == 1 && r.seq.report.ready_packets == n && !r.seq.report.refused, "one read, and the report says when");
    r.key(8400);  // 12.6 s
    expect(!hl2_filter_seq_ready(&r.seq) && hl2_filter_seq_in_line(&r.seq) == 0, "ended: not ready, nothing in line");
    expect(r.bus.pins == kTx, "and the relays stay through the hold");
    const int hold = r.run_until([&] { return r.bus.pins == kRest; }, 1000);
    expect(ms(hold) >= kHl2FilterHoldMs, "receive's byte goes back only after the hold");
    const int idle = r.run_until([&] { return r.seq.phase == Hl2FilterPhase::Idle; }, 1000);
    expect(idle >= 0 && hl2_filter_seq_in_line(&r.seq) == kRest, "then idle, receive's byte in line and read back");
    expect(!r.seq.report.restore_failed && r.seq.report.reads == 2, "with one more read");
    expect(r.bus.writes == 2, "two relay writes for the transmission");
    expect(!r.moved_hot, "no relay moved while keyed or held");
    expect(!r.bus.two_out && !r.bus.read_on_write, "one read out at a time, none on a write");
    expect(hl2_filter_seq_begin(&r.seq, kTx, 400), "and the next transmission may begin");
}

// A transmission through receive's own low-pass moves nothing.
static void test_same_byte()
{
    Rig r;
    expect(hl2_filter_seq_begin(&r.seq, kRest, 400) && hl2_filter_seq_ready(&r.seq), "the same byte: ready at once");
    r.key(100);
    r.run_until([&] { return r.seq.phase == Hl2FilterPhase::Idle; }, 1000);
    expect(r.seq.phase == Hl2FilterPhase::Idle && r.bus.writes == 0 && r.bus.reads == 0, "nothing written, nothing read");
}

// What must never key.
static void test_refusals()
{
    {
        Rig r;
        r.bus.stuck_pins = true;
        hl2_filter_seq_begin(&r.seq, kTx, 100);
        const int n = r.run_until([&] { return hl2_filter_seq_ready(&r.seq); }, 2000);
        expect(n < 0, "pins that do not follow the latch: never ready");
        expect(r.seq.report.refused && r.seq.report.differed > 0, "refused, and the report says the relays differed");
        expect(r.seq.phase == Hl2FilterPhase::Idle, "and it ends idle");
    }
    {
        Rig r;
        r.bus.no_chip = true;
        hl2_filter_seq_begin(&r.seq, kTx, 100);
        expect(r.run_until([&] { return hl2_filter_seq_ready(&r.seq); }, 2000) < 0, "no chip on the bus: never ready");
        expect(r.seq.report.refused && r.seq.report.restore_failed, "refused, and receive's byte could not be read back either");
        expect(hl2_filter_seq_in_line(&r.seq) == 0, "so nothing is known to be in line");
        r.bus.no_chip = false;
        expect(hl2_filter_seq_begin(&r.seq, kRest, 400) && !hl2_filter_seq_ready(&r.seq),
               "and the next transmission through receive's byte is not ready at once");
        expect(r.run_until([&] { return hl2_filter_seq_ready(&r.seq); }, 400) > 0 && r.seq.report.reads >= 1,
               "it writes and reads that byte first");
        expect(hl2_filter_seq_in_line(&r.seq) == kRest, "and then it is in line");
    }
    {
        Rig r;
        r.bus.lose_answers = 1000;
        hl2_filter_seq_begin(&r.seq, kTx, 100);
        expect(r.run_until([&] { return hl2_filter_seq_ready(&r.seq); }, 2000) < 0, "no answers: never ready");
        expect(r.seq.report.refused && r.seq.report.unanswered > 0, "refused, the reads unanswered");
        expect(!r.bus.two_out, "and still one read out at a time, by the answer's time limit");
    }
    {
        Rig r;
        hl2_filter_seq_begin(&r.seq, kTx, 10);  // 7 packets: under the settle time
        expect(r.run_until([&] { return hl2_filter_seq_ready(&r.seq); }, 2000) < 0 && r.seq.report.refused,
               "a deadline inside the settle time: refused, though the relays read back right");
        expect(r.bus.pins == kRest && !r.moved_hot, "and receive's byte is back");
    }
}

// What only delays it.
static void test_retries()
{
    {
        Rig r;
        r.bus.miss_writes = 2;
        hl2_filter_seq_begin(&r.seq, kTx, 400);
        const int n = r.run_until([&] { return hl2_filter_seq_ready(&r.seq); }, 400);
        expect(n > 0 && r.bus.pins == kTx, "a write the bus missed twice is sent again: ready");
        expect(r.seq.report.differed >= 1, "after a read that differed");
    }
    {
        Rig r;
        r.bus.busy_per_write = 6;
        hl2_filter_seq_begin(&r.seq, kTx, 400);
        const int n = r.run_until([&] { return hl2_filter_seq_ready(&r.seq); }, 400);
        expect(n > 0 && r.seq.report.dropped >= 1, "a read dropped by a slow write is asked again: ready");
    }
    {
        Rig r;
        r.bus.lose_answers = 1;
        hl2_filter_seq_begin(&r.seq, kTx, 400);
        const int n = r.run_until([&] { return hl2_filter_seq_ready(&r.seq); }, 400);
        expect(n > 0 && r.seq.report.unanswered == 1 && r.seq.report.reads == 2, "an answer lost is asked again: ready");
        expect(ms(n) >= kHl2FilterAnswerMs + kHl2FilterSettleMs, "after the answer's time limit");
    }
    {
        // An answer that left before this phase's write is not this phase's: a read still out from putting
        // receive's byte back, answered "matches" for a transmission that wants that same byte freshly read.
        Rig r;
        r.bus.no_chip = true;
        hl2_filter_seq_begin(&r.seq, kTx, 50);
        r.run_until([&] { return r.seq.phase == Hl2FilterPhase::Idle; }, 2000);  // refused; receive's byte unread
        r.bus.no_chip = false;
        r.bus.answer_delay = 12;
        Hl2FilterSeq& s = r.seq;
        s.asked_for = 0;  // a read out, sent before the begin below
        Hl2Status old{};
        old.command_response = true;
        old.address = 0x3d;
        old.data[2] = old.data[3] = kRest;
        hl2_filter_seq_begin(&s, kRest, 400);
        r.packet();
        hl2_filter_seq_status(&s, old);
        expect(s.phase == Hl2FilterPhase::Moving, "an answer to a read sent before the write does not make it ready");
        expect(r.run_until([&] { return hl2_filter_seq_ready(&s); }, 400) > 0, "its own read does");
    }
}

// Ended before it was ready: a cancel while the relays move.
static void test_cancel()
{
    Rig r;
    hl2_filter_seq_begin(&r.seq, kTx, 400);
    for (int n = 0; n < 4; ++n) {
        r.packet();
    }
    hl2_filter_seq_end(&r.seq);
    r.since_unkey = 0;
    expect(r.run_until([&] { return hl2_filter_seq_ready(&r.seq); }, 2000) < 0, "ended while moving: never ready");
    expect(r.seq.phase == Hl2FilterPhase::Idle && r.bus.pins == kRest && !r.moved_hot, "receive's byte back after the hold");
    // Receive's byte may change once idle, and the stream's own start is a fresh sequence.
    expect(hl2_filter_seq_set_rest(&r.seq, 0x50) && hl2_filter_seq_in_line(&r.seq) == 0, "idle: receive's byte may change, unread");
    expect(hl2_filter_seq_begin(&r.seq, 0x50, 400) && r.seq.phase == Hl2FilterPhase::Moving, "and a transmission on it reads it first");
    expect(r.run_until([&] { return hl2_filter_seq_ready(&r.seq); }, 400) >= 0 && hl2_filter_seq_in_line(&r.seq) == 0x50 && !r.seq.rest_unread, "read back: in line");
    hl2_filter_seq_init(&r.seq, kRest, 381);
    expect(r.seq.phase == Hl2FilterPhase::Idle && hl2_filter_seq_in_line(&r.seq) == kRest, "and init starts over");
}

// A queue entry on the second band an HL2 listens to, from its channel to the key (autoseq.md, The station's channels): its
// dial is the channel's (station_channel.h, tx_timing.h), its low-pass is the one built for that dial, and the
// session is told it is in line only once the relays read back so (hl2_radio_packet() passes this comparison to
// hl2_tx_packet(), which never keys without it: test_hl2_tx).
static void test_entry_on_second_band()
{
    const uint32_t station_hz = 14074000;  // operating on 20 m, a receiver on 40 m
    const RxChannel heard{7074000, RxMode::FT8};
    const uint8_t rest = hl2_n2adr_receive_filters_span(heard.dial_hz, station_hz);
    const TxPlan plan = tx_plan(1500, station_tx_dial_offset_hz(heard, station_hz), 50.0f);
    const uint32_t tx_dial_hz = station_hz + plan.dial_shift_hz;
    expect(tx_dial_hz == heard.dial_hz && plan.base_hz == 1500, "the entry goes out on the dial it was heard on");
    const uint8_t filter = hl2_n2adr_transmit_filter(tx_dial_hz + 1500, tx_dial_hz + 1550);
    expect(filter == 0x04 && (rest & 0x3F) == 0x08, "40 m's low-pass, with 20 m's in line for receive");
    const uint8_t tx_byte = static_cast<uint8_t>((rest & 0x40) | filter);
    const auto in_line = [&](const Rig& r) { return (hl2_filter_seq_in_line(&r.seq) & 0x3F) == filter; };
    {
        Rig r;
        hl2_filter_seq_init(&r.seq, rest, kRate);
        r.bus.written = r.bus.latch = r.bus.pins = r.last_sent = rest;
        expect(!in_line(r), "before the sequence its low-pass is not in line: no key");
        expect(hl2_filter_seq_begin(&r.seq, tx_byte, 60), "the hand-over begins the sequence");
        const int n = r.run_until([&] { return in_line(r); }, 400);
        expect(n > 0 && ms(n) < 60 && r.bus.pins == tx_byte, "in line, read back, inside the hand-over: it keys");
        r.key(4824);
        r.run_until([&] { return r.seq.phase == Hl2FilterPhase::Idle; }, 2000);
        expect(r.bus.pins == rest && !r.moved_hot, "and receive's byte is back, nothing moved under RF");
    }
    {
        Rig r;
        hl2_filter_seq_init(&r.seq, rest, kRate);
        r.bus.written = r.bus.latch = r.bus.pins = r.last_sent = rest;
        r.bus.stuck_pins = true;
        hl2_filter_seq_begin(&r.seq, tx_byte, 60);
        expect(r.run_until([&] { return in_line(r); }, 2000) < 0 && r.seq.report.refused,
               "a read-back that does not match: never in line, so never keyed");
    }
    // An entry on the higher band, or the station's own, needs the low-pass receive has: nothing to move.
    const uint8_t up = hl2_n2adr_transmit_filter(station_hz + 1500, station_hz + 1550);
    expect(static_cast<uint8_t>((rest & 0x40) | up) == rest, "the higher band's entry goes out through receive's byte");
}

// Three receivers, on 40, 20 and 10 m with 10 m's FT8 and FT4 on a receiver each (hl2.md, Receive): receive's
// low-pass is the highest band's whatever the receivers, so a transmission on either lower band moves its own in
// line and puts receive's back, and one on 10 m, on either of its dials, moves nothing.
static void test_entries_on_three_bands()
{
    const uint32_t station_hz = 28074000;
    const uint8_t rest = hl2_n2adr_receive_filters_span(7074000, 28180000);
    expect((rest & 0x3F) == 0x20, "three bands to 10 m: 10 m's low-pass in line for receive");
    const struct {
        RxChannel heard;
        uint8_t filter;
    } entries[] = {{{7074000, RxMode::FT8}, 0x04}, {{14074000, RxMode::FT8}, 0x08}, {{28180000, RxMode::FT4}, 0x20}};
    for (const auto& e : entries) {
        const TxPlan plan = tx_plan(1500, station_tx_dial_offset_hz(e.heard, station_hz), 50.0f);
        const uint32_t tx_dial_hz = station_hz + plan.dial_shift_hz;
        expect(tx_dial_hz == e.heard.dial_hz && plan.base_hz == 1500, "an entry goes out on the dial it was heard on");
        const uint8_t filter = hl2_n2adr_transmit_filter(tx_dial_hz + 1500, tx_dial_hz + 1550);
        expect(filter == e.filter, "through the low-pass built for that dial");
        const uint8_t tx_byte = static_cast<uint8_t>((rest & 0x40) | filter);
        Rig r;
        hl2_filter_seq_init(&r.seq, rest, kRate);
        r.bus.written = r.bus.latch = r.bus.pins = r.last_sent = rest;
        const auto in_line = [&] { return (hl2_filter_seq_in_line(&r.seq) & 0x3F) == filter; };
        if (tx_byte == rest) {
            expect(in_line(), "10 m's FT4, on its own receiver: receive's byte is its low-pass, nothing to move");
            continue;
        }
        expect(!in_line(), "a lower band's low-pass is not in line before the sequence: no key");
        expect(hl2_filter_seq_begin(&r.seq, tx_byte, 60), "the hand-over begins the sequence");
        const int n = r.run_until(in_line, 400);
        expect(n > 0 && ms(n) < 60 && r.bus.pins == tx_byte, "in line, read back, inside the hand-over: it keys");
        r.key(4824);
        r.run_until([&] { return r.seq.phase == Hl2FilterPhase::Idle; }, 2000);
        expect(r.bus.pins == rest && !r.moved_hot, "and receive's byte is back, nothing moved under RF");
    }
}

int main()
{
    test_clean();
    test_same_byte();
    test_refusals();
    test_retries();
    test_cancel();
    test_entry_on_second_band();
    test_entries_on_three_bands();
    if (g_fails) {
        fprintf(stderr, "test_hl2_filter_seq: %d failure(s)\n", g_fails);
        return 1;
    }
    printf("test_hl2_filter_seq: ok\n");
    return 0;
}
