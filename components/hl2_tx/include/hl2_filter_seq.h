#pragma once

// ============================================================================
// hl2_filter_seq.h — moving the N2ADR's low-pass for one transmission and back, with the relays read back before
// the key (docs/roadmap/several-channels.md, Later: a reply on any band an HL2 listens to moves the low-pass for
// the transmission).
//
// NOT RUN ON A RADIO, AND NOTHING CALLS IT YET. Host-tested against a model of the gateware's I2C bus
// (host_test_hl2_filter_seq), which is written from the same reading of the gateware as this file: the test holds
// the sequence to its rules, not the rules to the radio. An HL2 with two receivers stays receive only until the
// bench has run this (docs/architecture/hl2.md, Safety, 12).
//
// With a receiver on each of two bands the low-pass in line is the higher band's, so a transmission on the lower
// one needs its own low-pass in line first, or its second harmonic goes out. The sequence, one at a time:
//
//   write the transmission's filter byte, read the relays back until they match, let the contacts settle: READY;
//   the caller keys, sends and unkeys; hold; write receive's byte again and read it back.
//
// No match by the deadline is no key: the caller sends the transmission in a later slot. The byte never changes
// between READY and the end of the hold, so no relay moves under RF.
//
// Pure policy, as hl2_tx.h is: no sockets, no clock, no ESP-IDF, nothing allocated. Time is counted in the
// downstream packets the caller sends, at the steady rate it gives. One caller at a time, under the transport's lock.
// ============================================================================

#include <cstdint>

#include "hl2_proto.h"

// ---- The numbers. Each is a choice; none is measured. --------------------------------------------------------

// The read is not sent in the packet that carries a changed filter byte or the one after it: a read that meets
// the gateware's own write of the relays is dropped (i2c_bus2.v:151, :190-208).
constexpr int kHl2FilterReadGapPackets = 2;
// An answer is waited for this long before the read is asked again. The HL2's wiki says within 5 ms.
constexpr int kHl2FilterAnswerMs = 20;
// From relays that read back right to READY: a read-back shows the chip drives its pins, not that a contact has
// closed and stopped bouncing.
constexpr int kHl2FilterSettleMs = 20;
// From the caller's last keyed packet to moving the relays back: past the HL2's buffer and hang (hl2_tx.h, 40 ms
// and 12 ms) and its T/R relay.
constexpr int kHl2FilterHoldMs = 200;
// Putting receive's byte back is given up after this long, and said (Hl2FilterReport::restore_failed): receive
// through another band's low-pass loses signals, and harms nothing.
constexpr int kHl2FilterRestoreMs = 500;

enum class Hl2FilterPhase : uint8_t {
    Idle,       // receive's byte in line, as far as anything was ever told
    Moving,     // the transmission's byte written, not yet read back right
    Settling,   // read back right; the contacts' time
    Ready,      // the caller may key
    Holding,    // the transmission ended; the byte stays until the hold is over
    Restoring,  // receive's byte written, not yet read back right
};

// What one sequence did, for the log line a transmission ends with.
struct Hl2FilterReport {
    uint16_t reads;         // reads sent
    uint16_t dropped;       // answered with the request's own bytes
    uint16_t differed;      // answered with other relays than the byte
    uint16_t unanswered;    // not answered in kHl2FilterAnswerMs
    uint16_t ready_packets; // packets from hl2_filter_seq_begin() to READY; 0 if it never was
    bool refused;           // the deadline passed before READY: nothing was keyed
    bool restore_failed;    // receive's byte did not read back in kHl2FilterRestoreMs
};

struct Hl2FilterSeq {
    Hl2FilterPhase phase;
    uint8_t rest;            // receive's byte
    uint8_t wanted;          // the byte in line, or on its way
    int packets_per_second;
    int in_phase;            // packets sent since the phase began
    int deadline;            // Moving and Settling: packets left to be READY in
    int since_write;         // packets since the one that carried the byte; -1 while one is owed
    int asked_for;           // packets since a read was sent; -1 with none outstanding
    bool rest_unread;        // receive's byte did not read back when last put back: it is written and read again
                             // before anything is keyed through it
    Hl2FilterReport report;
};

// What the next downstream packet carries. `n2adr` is the filter byte of every register 0x00 sent, this packet's or
// a later one's. With `config` set this packet carries register 0x00; with `read` set it carries
// hl2_n2adr_readback_register(). Never both.
struct Hl2FilterPacket {
    uint8_t n2adr;
    bool config;
    bool read;
};

// Receive's byte in line, nothing moving. Also what a stream that stopped and started again begins from.
void hl2_filter_seq_init(Hl2FilterSeq* seq, uint8_t rest, int packets_per_second);

// Receive's byte changed (another band, another placement). False, and nothing changes, unless Idle: the caller
// asks again once it is. The new byte is not read back here, so it is not yet in line: the next transmission
// moves to its own byte and reads that, even when the two are the same.
bool hl2_filter_seq_set_rest(Hl2FilterSeq* seq, uint8_t rest);

// Starts the sequence for a transmission that needs `tx` in line, to be READY within deadline_ms. False, and
// nothing changes, unless Idle. With `tx` receive's own byte nothing moves and it is READY at once, as a
// transmission on the one band always was, unless that byte failed to read back when it was last put back.
bool hl2_filter_seq_begin(Hl2FilterSeq* seq, uint8_t tx, int deadline_ms);

// Once for each downstream packet, before it is built: counts it, and says what it carries.
Hl2FilterPacket hl2_filter_seq_packet(Hl2FilterSeq* seq);

// Each upstream frame's status, as it arrives.
void hl2_filter_seq_status(Hl2FilterSeq* seq, const Hl2Status& status);

// The caller may key: the transmission's byte read back right and settled, and the transmission not yet ended.
bool hl2_filter_seq_ready(const Hl2FilterSeq* seq);

// The byte known to be in line, for "may a signal from low to high Hz be transmitted now?"
// (hl2_n2adr_may_transmit()): the transmission's while READY, receive's while Idle, and 0, through which nothing
// may be transmitted, while anything is moving or held, or receive's byte did not read back.
uint8_t hl2_filter_seq_in_line(const Hl2FilterSeq* seq);

// The transmission is over, its last keyed packet sent, or it was never keyed: hold, then put receive's byte back.
// From READY, Moving or Settling; nothing otherwise. READY has no time limit of its own: every begin is the
// caller's to end.
void hl2_filter_seq_end(Hl2FilterSeq* seq);
