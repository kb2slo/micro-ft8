#include "hl2_filter_seq.h"

namespace {

int packets_for(const Hl2FilterSeq* seq, int ms)
{
    return (ms * seq->packets_per_second + 999) / 1000;
}

// A phase that writes `byte` and reads it back.
void write_byte(Hl2FilterSeq* seq, Hl2FilterPhase phase, uint8_t byte)
{
    seq->phase = phase;
    seq->wanted = byte;
    seq->in_phase = 0;
    seq->since_write = -1;
    // A read still out belongs to the phase before: its answer is not this one's. It is counted as unanswered
    // when its time is up, and no other is sent until then.
}

void enter(Hl2FilterSeq* seq, Hl2FilterPhase phase)
{
    seq->phase = phase;
    seq->in_phase = 0;
}

bool reading(const Hl2FilterSeq* seq)
{
    return seq->phase == Hl2FilterPhase::Moving || seq->phase == Hl2FilterPhase::Restoring;
}

}  // namespace

void hl2_filter_seq_init(Hl2FilterSeq* seq, uint8_t rest, int packets_per_second)
{
    *seq = Hl2FilterSeq{};
    seq->phase = Hl2FilterPhase::Idle;
    seq->rest = rest;
    seq->wanted = rest;
    seq->packets_per_second = packets_per_second > 0 ? packets_per_second : 1;
    seq->since_write = 0;
    seq->asked_for = -1;
}

bool hl2_filter_seq_set_rest(Hl2FilterSeq* seq, uint8_t rest)
{
    if (seq->phase != Hl2FilterPhase::Idle) {
        return false;
    }
    // A new byte is written but not read here: it counts as in line only once a transmission's move has read it.
    seq->rest_unread = seq->rest_unread || rest != seq->rest;
    seq->rest = rest;
    seq->wanted = rest;
    return true;
}

bool hl2_filter_seq_begin(Hl2FilterSeq* seq, uint8_t tx, int deadline_ms)
{
    if (seq->phase != Hl2FilterPhase::Idle) {
        return false;
    }
    seq->report = Hl2FilterReport{};
    if (tx == seq->rest && !seq->rest_unread) {
        enter(seq, Hl2FilterPhase::Ready);
        return true;
    }
    seq->deadline = packets_for(seq, deadline_ms);
    write_byte(seq, Hl2FilterPhase::Moving, tx);
    return true;
}

Hl2FilterPacket hl2_filter_seq_packet(Hl2FilterSeq* seq)
{
    Hl2FilterPacket out{seq->wanted, false, false};
    ++seq->in_phase;

    // A read out too long is given up, whatever the phase: only then may another be sent.
    if (seq->asked_for >= 0 && ++seq->asked_for > packets_for(seq, kHl2FilterAnswerMs)) {
        seq->asked_for = -1;
        ++seq->report.unanswered;
    }

    switch (seq->phase) {
        case Hl2FilterPhase::Moving:
            if (--seq->deadline < 0) {
                // No key. The byte may or may not have reached the relays: put receive's back either way.
                seq->report.refused = true;
                write_byte(seq, Hl2FilterPhase::Restoring, seq->rest);
                out.n2adr = seq->wanted;
            }
            break;
        case Hl2FilterPhase::Settling:
            if (--seq->deadline < 0) {
                seq->report.refused = true;
                write_byte(seq, Hl2FilterPhase::Restoring, seq->rest);
                out.n2adr = seq->wanted;
            } else if (seq->in_phase > packets_for(seq, kHl2FilterSettleMs)) {
                seq->report.ready_packets = static_cast<uint16_t>(seq->report.ready_packets + seq->in_phase);
                enter(seq, Hl2FilterPhase::Ready);
            }
            break;
        case Hl2FilterPhase::Holding:
            if (seq->in_phase > packets_for(seq, kHl2FilterHoldMs)) {
                if (seq->wanted == seq->rest && !seq->rest_unread) {
                    enter(seq, Hl2FilterPhase::Idle);  // nothing moved for this transmission
                } else {
                    write_byte(seq, Hl2FilterPhase::Restoring, seq->rest);
                    out.n2adr = seq->wanted;
                }
            }
            break;
        case Hl2FilterPhase::Restoring:
            if (seq->in_phase > packets_for(seq, kHl2FilterRestoreMs)) {
                seq->report.restore_failed = true;
                seq->rest_unread = true;
                enter(seq, Hl2FilterPhase::Idle);
            }
            break;
        default:
            break;
    }

    if (reading(seq)) {
        if (seq->since_write < 0) {
            out.config = true;
            seq->since_write = 0;
        } else {
            ++seq->since_write;
            if (seq->asked_for < 0 && seq->since_write >= kHl2FilterReadGapPackets) {
                out.read = true;
                seq->asked_for = 0;
                ++seq->report.reads;
            }
        }
    }
    return out;
}

void hl2_filter_seq_status(Hl2FilterSeq* seq, const Hl2Status& status)
{
    const Hl2Readback answer = hl2_n2adr_readback_check(status, seq->wanted);
    if (answer == Hl2Readback::NotAnAnswer || seq->asked_for < 0) {
        return;  // a status word, or an answer nothing is waiting for
    }
    // Only a read sent after this phase's write speaks for this phase: one from the phase before is still out
    // when asked_for has counted more packets than this phase's write has.
    const bool ours = reading(seq) && seq->since_write >= 0 && seq->asked_for <= seq->since_write - kHl2FilterReadGapPackets;
    seq->asked_for = -1;
    if (!ours) {
        return;
    }
    switch (answer) {
        case Hl2Readback::Matches:
            if (seq->phase == Hl2FilterPhase::Moving) {
                seq->rest_unread = seq->rest_unread && seq->wanted != seq->rest;
                seq->report.ready_packets = static_cast<uint16_t>(seq->in_phase);
                enter(seq, Hl2FilterPhase::Settling);
            } else {
                seq->rest_unread = false;
                enter(seq, Hl2FilterPhase::Idle);
            }
            break;
        case Hl2Readback::Dropped:
            ++seq->report.dropped;  // asked again in the next packet
            break;
        default:
            ++seq->report.differed;
            seq->since_write = -1;  // the write may have been missed (i2c_bus2.v:195-207): send the byte again
            break;
    }
}

bool hl2_filter_seq_ready(const Hl2FilterSeq* seq)
{
    return seq->phase == Hl2FilterPhase::Ready;
}

uint8_t hl2_filter_seq_in_line(const Hl2FilterSeq* seq)
{
    switch (seq->phase) {
        case Hl2FilterPhase::Idle:
            return seq->rest_unread ? 0 : seq->wanted;
        case Hl2FilterPhase::Ready:
            return seq->wanted;
        default:
            return 0;
    }
}

void hl2_filter_seq_end(Hl2FilterSeq* seq)
{
    switch (seq->phase) {
        case Hl2FilterPhase::Ready:
        case Hl2FilterPhase::Moving:
        case Hl2FilterPhase::Settling:
            enter(seq, Hl2FilterPhase::Holding);
            break;
        default:
            break;
    }
}
