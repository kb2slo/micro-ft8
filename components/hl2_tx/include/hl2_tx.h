#pragma once

// ============================================================================
// hl2_tx.h — one transmission on an HL2, packet by packet, and everything that may end it early
// (docs/architecture/hl2.md, Transmit and Safety).
//
// The HL2 is keyed by the samples themselves: each packet that carries samples with MOX set keeps it transmitting,
// and it unkeys by itself a few milliseconds after they stop. So a transmission is a run of keyed packets: silence
// while the T/R relay settles, the waveform (components/gfsk_tx), a tail of zeros. This file decides, once for every
// downstream packet, whether that packet is keyed and what it carries, and ends the run early for a standing-wave
// ratio that stays high, a hot board, a writer that fell behind, a FIFO that ran dry or a stream that stopped.
//
// Pure policy: no sockets, no clock of its own, no ESP-IDF, nothing allocated. The caller gives it the time and the
// HL2's telemetry and sends what it is handed. One caller at a time: the board's glue holds a lock around every call
// (poe_p4/main/hl2_transport.cpp). Host-tested against a model of the HL2's transmit FIFO (host_test_hl2_tx).
// ============================================================================

#include <cstdint>

#include "gfsk_tx.h"
#include "hl2_proto.h"

// ---- The numbers. Each is a choice, none is measured on this unit yet: docs/architecture/hl2.md, Safety. ---------

// How much the HL2 gathers before it plays, which is also how long RF follows the samples: under the FIFO's 85 ms,
// over any stall this task has shown. And how long it stays keyed once the samples stop.
constexpr int kHl2TxLatencyMs = 40;
constexpr int kHl2TxHangMs = 12;
// Keyed silence sent ahead of the first tone, on top of the latency: the T/R relay and the PA's bias have both
// by the time the first tone plays. The least: a request may ask for more, up to the most, which is what an
// amplifier keyed from the HL2 needs (the operator's minimum TX delay: docs/architecture/hl2.md, Transmit).
constexpr int kHl2TxLeadInMs = 20;
constexpr int kHl2TxMaxLeadInMs = 500;
// Zeros after the last tone sample: the HL2 holds the last sample it was given while it waits out the hang.
constexpr int kHl2TxTailSamples = HL2_TX_SAMPLES_PER_PACKET;
// A cancel, or a fault found while the stream is whole, ramps the carrier down over this long: no click.
constexpr int kHl2TxStopRampMs = 5;
// Keyed packets further apart than this end the transmission: by then the FIFO is nearly empty, and filling the
// hole would hold the radio keyed by a writer that is not keeping up.
constexpr int kHl2TxGapMs = 30;
// A transmission whose first tone would start more than this late never keys: its caller counts the tones by the
// clock and takes the radio back a little after the last (tx_scheduler.cpp, 85 ms after this session ends), so a
// later one would be cut short and still count as sent. A stall of this task around keying is what makes one late.
constexpr int kHl2TxMaxLateMs = 30;
// The FIFO's recovery flag is believed only this long after keying: a status word is up to two reads old.
constexpr int kHl2TxFifoGraceMs = 30;
// A sequence gap upstream is made up with this many extra packets at most, so the FIFO keeps its depth.
constexpr int kHl2TxMaxCatchUpPackets = 16;
// The transmit packets that receive packets just arrived call for. A transmit packet holds 126 samples at 48 kHz
// whatever the receivers, and a receive packet holds fewer the more receivers share it (126, 72, 50, 38 for one to
// four), so one down for each one up keeps the FIFO's depth with one receiver only. Paced by the samples received a
// receiver, as Quisk does (microphone.c, quisk_hermes_tx_send(), read at 96c7d12). `carried` is the samples no
// transmit packet has answered yet: 0 at a stream's start, and the caller's to keep.
inline int hl2_tx_packets_due(int* carried, int receivers, uint32_t rx_packets)
{
    const int per_packet = 2 * hl2_samples_per_frame(receivers);
    if (per_packet == 0) {
        return 0;
    }
    const int64_t samples = *carried + static_cast<int64_t>(per_packet) * rx_packets;
    *carried = static_cast<int>(samples % HL2_TX_SAMPLES_PER_PACKET);
    return static_cast<int>(samples / HL2_TX_SAMPLES_PER_PACKET);
}
// The standing-wave latch: this ratio or worse, with at least this much forward power, for this long.
constexpr float kHl2TxSwrLimit = 3.0f;
constexpr float kHl2TxSwrMinForwardWatts = 0.05f;
constexpr int kHl2TxSwrTripMs = 100;
// What a transmission reports of its power is the mean over its steady carrier: from this long after the first
// tone plays until the last tone sample is handed over. Quisk's SWR is from a mean of readings too, begun afresh at
// key-down (hermes/quisk_hardware.py, HeartBeat()). Under the latch's 100 ms, so a trip still leaves a reading.
constexpr int kHl2TxPowerSettleMs = 50;
// What is shown of a transmission's power while it lasts is the mean of its last this many readings (a quarter
// second) once it has them: a Tune carrier is watched while a tuner is adjusted, and the mean over all of a long
// carrier would lag the antenna by most of its length. What a transmission teaches the next, and the forward
// latch, are still from the mean over the whole steady carrier (Hl2TxReport).
constexpr uint32_t kHl2TxRecentReadings = 95;
// The forward latch: at a level of this or more, a steady carrier whose first readings, this many (half a second),
// average under what the standing-wave latch needs to read anything. The meter is blind or nothing is going out,
// and either way nothing would catch a bad antenna. Under this level a weak band's first transmission, which
// starts low (Hl2TxLevels, below), may fairly read that little, and the bench level always does.
constexpr int kHl2TxForwardFromMilliwatts = 500;
constexpr uint32_t kHl2TxNoForwardReadings = 190;
// No transmission starts, and one under way stops, above this: under the 55 C at which the gateware cuts the
// transmitter off without telling anyone. While keyed it has to read over for this long on end: in the first
// packets after it is keyed this unit's temperature and power words have read 0, 250 C and 5 W with nothing yet
// played (bench, 2026-12-15, gateware 74.2), so no reading taken then is believed by itself.
constexpr float kHl2TxMaxTemperatureC = 50.0f;
constexpr int kHl2TxTemperatureTripMs = 100;
// The receiver's gain while keyed: its least. It hears its own transmitter, and Quisk's default is the same
// (hermes_TxLNA_dB, quisk_conf_defaults.py), as is what the gateware's own CW keyer takes (ad9866.v:150).
constexpr int kHl2TxReceiveGainDb = -12;
// Output is set by the samples alone: the drive register stays at its top step and a level is the samples'
// amplitude under full scale, found from the HL2's own forward reading (Hl2TxLevels, below; hl2.md, Transmit).
constexpr int kHl2TxDriveStep = HL2_TX_DRIVE_STEPS - 1;
// The HL2's up-converter takes Q the other way round from I = cos, Q = sin (hl2.md, Facts), as its receiver sends it.
constexpr bool kHl2TxNegateQ = true;

// A steady carrier (Tune, and an amplifier's prime: docs/architecture/hl2.md, Tune) is a transmission like any
// other, of one tone throughout: these symbols, each this long, which comes to 31.5 s. That is longer than
// anything lets a carrier stand (the TX watchdog's cap on Tune), so one is always ended by hl2_tx_stop() or a
// fault and never by its own length. Its first and last 37.5 ms are the waveform's own ramp, as a message's are.
inline constexpr uint8_t kHl2TxCarrierSymbols[kGfskTxMaxSymbols] = {};
constexpr uint32_t kHl2TxCarrierSamplesPerSymbol = 14400;
constexpr int kHl2TxCarrierMs = kGfskTxMaxSymbols * static_cast<int>(kHl2TxCarrierSamplesPerSymbol / 48);

// An SWR sweep's carrier (docs/architecture/hl2.md, Safety): held across a band's points, at Tune's level and no
// more, its frequency moved under it by the caller (the transmit NCO; the samples are the same tone throughout).
// A high standing wave is what it is there to read, so neither latch is set by it (Hl2TxRequest::sweep); one set
// before it still refuses it, and everything else that ends a carrier ends it. Each point is begun with
// hl2_tx_sweep_point(), and a carrier with no point begun for kHl2TxSweepHoldMs is taken off as hl2_tx_stop()
// takes one off: a sweep that stopped asking leaves no carrier. A point is 0.3 s (swr_sweep.cpp).
constexpr int kHl2TxSweepHoldMs = 1500;
// A point's reading: the power words settle within 0.15 s of a move (bench, 2026-12-18: the reading at the move
// is the old frequency's, 50 ms on most of the way, settled by 150 ms), so that many of the steady carrier's
// readings are passed over, about 380 a second, and the mean of those after is given once there are 50 ms of them.
constexpr uint32_t kHl2TxSweepSettleReadings = 57;
constexpr uint32_t kHl2TxSweepMinReadings = 19;

// Why a transmission did not start, or ended before its last tone.
enum class Hl2TxFault : uint8_t {
    None,
    Busy,         // one is already under way
    Signal,       // the waveform was refused: no symbols, a tone outside the sampled band, or no level
    SwrLatched,   // the latch is set: nothing transmits until hl2_tx_clear_latches()
    Swr,          // this transmission set it
    NoForward,    // the forward latch: set by this transmission, or still set when one was begun
    Temperature,  // over kHl2TxMaxTemperatureC (while keyed, for kHl2TxTemperatureTripMs), or no temperature yet
    Inhibited,    // the HL2's TX-inhibit input is asserted
    Gap,          // keyed packets came more than kHl2TxGapMs apart, or it would have keyed over kHl2TxMaxLateMs late
    FifoDry,      // the HL2 reported its transmit FIFO ran empty, or overflowed, while keyed
    Stream,       // the stream stopped
    Filter,       // the low-pass built for it was not in line when it was due to key: never keyed
};

const char* hl2_tx_fault_name(Hl2TxFault fault);

enum class Hl2TxState : uint8_t {
    Idle,
    Armed,  // begun, not yet keyed: the first tone is still more than the latency and lead-in away
    Keyed,  // every packet carries samples
};

struct Hl2TxRequest {
    const uint8_t* symbols;       // tones 0..7
    int n_symbols;
    float base_hz;                // tone 0, from the transmit NCO
    uint32_t samples_per_symbol;  // at 48 kHz
    float bt;                     // kGfskTxBtFt8 or kGfskTxBtFt4
    int64_t first_tone_us;        // when the first symbol starts on the air, on the caller's clock
    float amplitude;              // of full scale, over 0 and at most 1: hl2_tx_level_amplitude()
    int milliwatts;               // the level it is for: the forward latch is kept from kHl2TxForwardFromMilliwatts
    int lead_in_ms;               // keyed silence ahead of the first tone, on top of the latency; under
                                  // kHl2TxLeadInMs (0, say) is taken as that, over kHl2TxMaxLeadInMs is refused
    bool sweep;                   // an SWR sweep's carrier (kHl2TxSweepHoldMs): neither latch is set by it
};

// What one transmission did, for the log: kept until the next begins.
struct Hl2TxReport {
    Hl2TxFault fault;         // None: no fault ended it
    bool stopped;             // hl2_tx_stop() ended it before its last tone
    uint32_t keyed_packets;
    uint32_t tone_samples;    // waveform samples handed over
    int32_t start_late_us;    // the first tone against first_tone_us; 0 or more
    int32_t key_to_rf_us;     // keyed this long before the first tone plays: the lead-in and the latency
    uint32_t max_gap_us;      // the longest wait between two keyed packets
    uint16_t fifo_min;        // samples waiting in the HL2's FIFO, once it was playing
    uint16_t fifo_max;
    uint32_t power_readings;  // packets in the steady carrier (kHl2TxPowerSettleMs), whose readings these are:
    float forward_code;       // the mean of the larger power word, and of the other
    float reverse_code;
    bool power_words_swapped; // the larger was the word the protocol names reverse
    float current_code;       // the mean of the PA current word (hl2_pa_current_a())
    float max_temperature_c;  // taken once the HL2 is playing, a latency after keying
    uint16_t hot_packets;     // keyed packets whose temperature read over the limit, tripped or not
    uint16_t clipped_packets; // keyed packets, once the HL2 was playing, whose status said the ADC clipped
};

struct Hl2Tx {
    Hl2TxState state;
    bool swr_latched;
    bool forward_latched;      // the forward latch: as swr_latched, nothing transmits until hl2_tx_clear_latches()
    bool needs_forward;        // this transmission's level is one the forward latch is kept for
    bool sweep;                // a sweep's carrier: the standing-wave latch is not set by it either
    int64_t sweep_point_us;    // when its point in hand was begun (kHl2TxSweepHoldMs)
    uint32_t point_skip;       // readings of that point still to pass over (kHl2TxSweepSettleReadings)
    uint32_t point_n;          // and those taken since
    uint32_t point_forward_sum;
    uint32_t point_reverse_sum;
    bool stopping;             // ramping down, or already tailing off, by request or fault
    float amplitude;           // this transmission's, of full scale
    int64_t lead_in_us;        // this transmission's keyed silence ahead of the first tone
    int64_t first_tone_us;
    int64_t keyed_at_us;
    int64_t last_packet_us;
    int64_t swr_over_since_us; // 0: not over the limit
    int64_t hot_since_us;      // 0: not over the temperature limit
    uint32_t forward_sum;      // the power and current words over the steady carrier, as the protocol names them
    uint32_t reverse_sum;
    uint32_t current_sum;
    uint32_t recent_forward_sum;  // the readings since the last kHl2TxRecentReadings were averaged
    uint32_t recent_reverse_sum;
    uint16_t recent_n;
    bool recent_read;          // recent_forward and recent_reverse hold a mean: hl2_tx_power_swr() gives them
    float recent_forward;      // the larger power word's mean over the last whole kHl2TxRecentReadings, and the other's
    float recent_reverse;
    uint32_t lead_samples;     // silence still to send before the first tone
    uint32_t tail_samples;     // zeros still to send after the last
    Hl2TxReport report;
    GfskTx waveform;
    float frames[2 * HL2_TX_SAMPLES_PER_PACKET];  // one packet of the waveform on its way to 16 bits
};

// Idle, both latches clear.
void hl2_tx_init(Hl2Tx* tx);

// Arms a transmission. None when armed; otherwise why not, and nothing is armed. The telemetry must already hold a
// temperature: an HL2 that has not said how warm it is does not transmit.
Hl2TxFault hl2_tx_begin(Hl2Tx* tx, const Hl2TxRequest& request, const Hl2Telemetry& telemetry, int64_t now_us);

// Once for every downstream packet, in order. True: the packet is keyed and iq holds its
// HL2_TX_SAMPLES_PER_PACKET samples (I then Q). False: it is not, and iq is untouched.
// `filter_in_line`: the low-pass built for this transmission is in line, read back from the radio where it was
// moved for it (hl2_filter_seq.h). Asked only when an armed transmission is due to key: false then, and it ends
// with Hl2TxFault::Filter and never keys. Once keyed it is not asked again, since nothing moves a relay until
// the transmission has ended.
bool hl2_tx_packet(Hl2Tx* tx, int64_t now_us, const Hl2Telemetry& telemetry, int16_t* iq, bool filter_in_line = true);

// Ends the transmission early: an armed one never keys; a keyed one ramps down and tails off, and the session is
// Idle within a few packets. One stopped before its first tone sample sends no tone at all, only zeros. The HL2
// goes on playing what it was sent: RF ends the latency, the ramp and the hang after that (some 60 ms).
// Nothing if none is under way. Not a fault: the report says stopped.
void hl2_tx_stop(Hl2Tx* tx);

// The stream stopped (the link, the HL2, another radio chosen): no more packets will be sent. Idle at once.
void hl2_tx_stream_lost(Hl2Tx* tx);

// The operator's reset of the standing-wave latch and the forward latch.
void hl2_tx_clear_latches(Hl2Tx* tx);

// Forward power and the standing-wave ratio as this transmission reads them now, or as the last one did at its
// end: the mean of its steady carrier's last kHl2TxRecentReadings, and before it has that many, of what it has.
// False before any reading, or with a forward one under kHl2TxSwrMinForwardWatts.
bool hl2_tx_power_swr(const Hl2Tx* tx, float* watts, float* swr);

// A sweep's carrier is on a new frequency from now: the point's reading starts again, and the carrier is held
// for kHl2TxSweepHoldMs more. Nothing for any other transmission.
void hl2_tx_sweep_point(Hl2Tx* tx, int64_t now_us);
// That point's forward power and standing-wave ratio: the mean since it settled. False until there are
// kHl2TxSweepMinReadings of them, with a forward one under kHl2TxSwrMinForwardWatts, and for any other transmission.
bool hl2_tx_sweep_point_swr(const Hl2Tx* tx, float* watts, float* swr);

// ---- Output held to the level asked for (docs/architecture/hl2.md, Transmit) ----------------------------------------
//
// What full-scale samples put out differs from one HL2 to the next, from band to band, and with the level itself:
// the one unit measured gave 4.8 W of full scale at its 0.1 W level and 7.9 W at 3 W, on 20 m. So a level is held
// by the HL2's own forward reading: what a transmission read sets the amplitude of the next one on that band at
// that level. Quisk leaves this to the operator, who turns each band's level down until a load shows 5 W.
// Nothing here changes a transmission under way, and nothing is kept past a stream: an HL2 that streams again
// may be another unit, or the same one on another supply.

constexpr int kHl2TxBands = 10;       // 160, 80, 60, 40, 30, 20, 17, 15, 12 and 10 m: hl2_tx_band()
constexpr int kHl2TxLevelsKept = 8;   // levels remembered a band; a ninth takes the place of the oldest
// Where a band and level not yet read start from: more full-scale output than a unit is expected to have, so
// the first transmission is under the level asked for, and the second on it.
constexpr int kHl2TxFullStartMilliwatts = 8000;
// The least full-scale output a reading is believed to show. One that says less is a meter reading low (a dead
// detector, a filter board this calibration is not for) or a band this unit is weak on: the amplitude stops
// rising here, which leaves the output under what was asked for if the reading is true.
constexpr int kHl2TxFullLeastMilliwatts = 3000;
// A transmission teaches the next only with this many power readings: a second of steady carrier.
constexpr uint32_t kHl2TxLevelMinReadings = 380;

struct Hl2TxLevels {
    struct Kept {
        uint16_t milliwatts;       // the level; 0: nothing kept here
        uint16_t full_milliwatts;  // what full scale would read, as that level's last transmission read it
    };
    Kept kept[kHl2TxBands][kHl2TxLevelsKept];
    uint8_t next[kHl2TxBands];     // where a level not yet kept goes
    // The transmission that last read low (ReadsLow), for the operator: its band, its level and what it read.
    // One is enough to say, and a figure for every band and level is static RAM the station has not got
    // (docs/architecture/memory.md). low_milliwatts 0: none.
    uint8_t low_band;
    uint16_t low_level;
    uint16_t low_milliwatts;
};

// Nothing read: every band and level starts from kHl2TxFullStartMilliwatts.
void hl2_tx_levels_init(Hl2TxLevels* levels);

// The band a frequency is taken as: 0 for 160 m up to kHl2TxBands - 1 for 10 m, the nearest for one between.
int hl2_tx_band(uint32_t hz);

// The samples' amplitude, of full scale, for `milliwatts` on `band`: power taken to go as its square, through
// what full scale last read there at that level. 0 for no level or no such band; never over 1, which is all the
// HL2 has when the level is more than it reads full scale as giving.
float hl2_tx_level_amplitude(const Hl2TxLevels* levels, int band, int milliwatts);

enum class Hl2TxLevelRead : uint8_t {
    NotRead,   // nothing learned: it ended on a fault, or had under kHl2TxLevelMinReadings readings
    Held,      // its reading is what the next transmission on this band at this level starts from
    ReadsLow,  // it read under kHl2TxFullLeastMilliwatts of full scale: the next starts from that, and no higher
};

// What the transmission just ended, sent at `amplitude` for `milliwatts` on `band`, teaches the next.
Hl2TxLevelRead hl2_tx_level_note(Hl2TxLevels* levels, int band, int milliwatts, float amplitude, const Hl2TxReport& report);

// What the last transmission to read low (ReadsLow) read, in milliwatts, if it was on `band` at `milliwatts`: the
// output there is not what was asked for, and the operator is told (docs/architecture/hl2.md, Transmit). 0 once a
// transmission there has read as it should, and for any other band or level, one that read low before the last
// that did included: that one says so again at its next transmission.
int hl2_tx_level_low(const Hl2TxLevels* levels, int band, int milliwatts);

// ---- The registers a station that transmits keeps writing ----------------------------------------------------------

constexpr int kHl2TxMoreNcos = 3;  // receivers past the first: the gateware has four

struct Hl2TxRegisters {
    Hl2Register config;  // rate, receivers, the N2ADR byte
    Hl2Register lna;
    Hl2Register rx_nco;
    Hl2Register tx_nco;
    Hl2Register more_nco[kHl2TxMoreNcos];  // the NCOs of receivers past the first, `more` of them
    int more = 0;
    Hl2Register drive;   // hl2_tx_drive_register()
    Hl2Register buffer;  // hl2_tx_buffer_register(kHl2TxLatencyMs, kHl2TxHangMs)
    Hl2Register tx_lna;  // hl2_tx_lna_register(kHl2TxReceiveGainDb)
};

// The two registers downstream packet `sequence` carries: config, LNA, drive, buffer and the keyed gain in turn,
// beside the receive and transmit NCOs in turn, every receiver's, so each is written again at least every fifth
// packet (13 ms) and one lost packet costs nothing.
void hl2_tx_register_pair(const Hl2TxRegisters& registers, uint32_t sequence, Hl2Register* first, Hl2Register* second);
