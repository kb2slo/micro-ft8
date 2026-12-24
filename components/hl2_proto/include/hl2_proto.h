#pragma once

// ============================================================================
// hl2_proto.h — the Hermes-Lite 2's openHPSDR Protocol 1 wire format (docs/roadmap/hl2-support.md,
// Backend, row mg9c).
//
// Pure codec: no sockets, no globals, no ESP-IDF, nothing allocated. Host-tested (host_test_hl2_proto). The wire
// contract is this header plus the golden frames in host_mock/hl2_golden/, recorded from the operator's HL2 on
// gateware 74.2. Written from the gateware's behaviour (softerhardware/Hermes-Lite2, cited per field) and the
// openHPSDR documents; no client's code was copied.
//
// TWO ENCODERS, ONE THAT CANNOT KEY. hl2_encode_control_packet() builds what receive sends: MOX clear, zero
// transmit samples, and only the receive registers. hl2_encode_tx_packet() is the only thing here that can set
// MOX, and only together with a full packet of samples; it also takes the transmit registers. Neither will
// encode what would take away one of the gateware's own protections (docs/architecture/hl2.md, Safety): a PTT
// hang of 31, register 0x39 (the watchdog switch), or a bit of register 0x00 this header does not name.
//
// Every multi-byte field on the wire is big-endian.
// ============================================================================

#include <cstddef>
#include <cstdint>

constexpr uint16_t HL2_PORT = 1024;
constexpr size_t HL2_DISCOVERY_REQUEST_LEN = 63;
constexpr size_t HL2_DISCOVERY_REPLY_LEN = 60;
constexpr size_t HL2_START_STOP_LEN = 64;
constexpr size_t HL2_PACKET_LEN = 1032;  // EF FE 01, endpoint, 32-bit sequence, two 512-byte frames
constexpr size_t HL2_FRAME_LEN = 512;    // 7F 7F 7F, C0..C4, 504 bytes of samples
constexpr int HL2_MAX_RECEIVERS = 4;     // the standard hl2b5up_main gateware
constexpr uint8_t HL2_BOARD_ID = 0x06;

// ---- Discovery -------------------------------------------------------------------------------------------------

// The 60-byte reply (gateware rtl/usopenhpsdr1.v:265-307; reply byte n is case label 0x3b - n).
struct Hl2DiscoveryReply {
    bool running;                  // status byte: 02 stopped, 03 running
    uint8_t mac[6];
    uint8_t gateware_major;        // 74 for 74.2
    uint8_t gateware_minor;
    uint8_t board_id;              // HL2_BOARD_ID on an HL2
    uint8_t receivers;
    uint8_t board;                 // BOARD[5:0]
    uint8_t static_ip[4];          // 0.0.0.0 when the EEPROM holds none
    uint8_t response_control;      // {ext CW key, PTT, EXTTR, internal T/R, tx_on, cw_on, clip count[1:0]}
    uint16_t temperature_code;     // 12-bit ADC codes; see hl2_temperature_c()
    uint16_t forward_code;
    uint16_t reverse_code;
    uint16_t bias_code;
    uint8_t tx_buffer_latency_ms;  // 10 at power-on on 74.2 (usopenhpsdr1.v:108)
    uint8_t ptt_hang_ms;           // 4 at power-on on 74.2 (usopenhpsdr1.v:109)
};

// Writes the 63-byte request (EF FE 02 and 60 zeros). Returns its length, or 0 if cap is too small.
size_t hl2_encode_discovery_request(uint8_t* out, size_t cap);

// False unless data is a 60-byte HL2 discovery reply (EF FE, status 02 or 03, board ID 0x06).
bool hl2_parse_discovery_reply(const uint8_t* data, size_t len, Hl2DiscoveryReply* out);

// Degrees Celsius from the temperature code (docs/roadmap/hl2-support.md, Facts).
float hl2_temperature_c(uint16_t code);

// ---- Start and stop --------------------------------------------------------------------------------------------

// EF FE 04 01 (IQ on, no bandscope) or EF FE 04 00, padded to 64 bytes. Returns the length, or 0.
size_t hl2_encode_start(uint8_t* out, size_t cap);
size_t hl2_encode_stop(uint8_t* out, size_t cap);

// ---- Downstream: receive registers -----------------------------------------------------------------------------

enum class Hl2RxRate : uint8_t { Rate48k = 0, Rate96k = 1, Rate192k = 2, Rate384k = 3 };

// One register write: a 6-bit address and its 32-bit value (C1..C4). A frame carries one.
struct Hl2Register {
    uint8_t address;
    uint32_t value;
    bool request = false;  // C0[7]: the HL2 answers upstream (Hl2Status::command_response). Only the read below.
};

// Register 0x00: rate [25:24], the N2ADR filter byte [23:17], last receiver [6:3], duplex [2]
// (radio_openhpsdr1/radio.v:269; docs/roadmap/hl2-support.md, Facts). Duplex is always set, so the receive NCOs stay independent of the TX
// NCO. False unless 1 <= receivers <= HL2_MAX_RECEIVERS.
bool hl2_config_register(Hl2RxRate rate, int receivers, Hl2Register* out, uint8_t n2adr = 0);

// The N2ADR filter byte for receiving at hz (docs/roadmap/hl2-support.md, Facts): b0 160 m, b1 80 m, b2 60/40 m, b3 30/20 m, b4 17/15 m,
// b5 12/10 m low-pass, in the receive path as well as transmit. The receive high-pass (about 2.5 MHz at -3 dB,
// 45 dB down at 1 MHz) is in line only with b6 set, and never while the HL2 transmits, when the board takes it
// out by itself: so says the board's designer (james.ahlstrom.name/hl2filter), whose Quisk sets b6 on every
// band but 160 m (Hermes_BandDict, quisk_conf_defaults.py). So b6 is set from 2.5 MHz up; below, the high-pass
// would cost 160 m 17 dB.
uint8_t hl2_n2adr_receive_filters(uint32_t hz);

// The same byte for receivers tuned from low_hz to high_hz at once, on one band or several: the low-pass built
// for the highest, which everything below it passes too, and the high-pass in line only while the lowest is
// above it. With low_hz == high_hz it is hl2_n2adr_receive_filters().
uint8_t hl2_n2adr_receive_filters_span(uint32_t low_hz, uint32_t high_hz);

// Registers 0x02..0x05: receiver 0..3's NCO, in hertz (radio.v:255). False for another receiver or above 38.4 MHz.
bool hl2_nco_register(int receiver, uint32_t hz, Hl2Register* out);

// Register 0x0a in direct mode, bit 6: gain -12..+48 dB (ad9866.v:133). False outside that range.
bool hl2_lna_register(int gain_db, Hl2Register* out);

// Listen's gain (docs/architecture/listen.md, The stream): most where nothing clips, found by stepping down
// from +20 dB, and never back up within a stream. What a filter byte settled at is kept for a quarter of an hour
// after its last use, so going back to a band starts where it left it and not with seconds of a clipping ADC;
// after that the band may have changed (medium wave by day and by night differ by 10 dB), and it is found again.
constexpr int kHl2ListenGainStartDb = 20;
constexpr int kHl2ListenGainFloorDb = -12;
constexpr int64_t kHl2ListenGainKeptUs = 15LL * 60 * 1000 * 1000;
constexpr int kHl2ListenGainBands = 8;  // more than the filter bytes hl2_n2adr_receive_filters() gives

struct Hl2ListenGain {
    struct {
        uint8_t filters;
        int8_t db;
        bool set;
        int64_t at_us;
    } kept[kHl2ListenGainBands];
};

// The gain to start at under this filter byte: what hl2_listen_gain_keep() last kept for it, if that is recent.
int hl2_listen_gain_start(const Hl2ListenGain* g, uint8_t filters, int64_t now_us);
// Keeps db as this filter byte's gain, as of now.
void hl2_listen_gain_keep(Hl2ListenGain* g, uint8_t filters, int db, int64_t now_us);
// How long a window of status words was, which is what its share of clipped ones is held against.
enum class Hl2GainWindow : uint8_t {
    Quarter,  // 0.25 s: more than a quarter clipped is an ADC clipping all the time, and 6 dB less at once
    Second,   // 1 s: more than 1% clipped is 3 dB less, the rule FT8's stream has
    Long,     // 4 s: more than 0.1% clipped, and four words at least, is 3 dB less: an ADC that clips now and
              // then for as long as it is listened to, which a second's 1% never catches
};
constexpr int kHl2ListenGainQuartersPerLong = 16;

// The gain after a window in which `clipped` of `words` status words had the ADC clipped. Never under the floor.
int hl2_listen_gain_step(int db, uint32_t clipped, uint32_t words, Hl2GainWindow window);
// Whether a quarter-second window is the receiver overloading, to be said on the page: more than 1% of it
// clipped. A stray clipped word is not: it is the Long window's to act on, and nothing a listener need read.
bool hl2_listen_overloading(uint32_t clipped, uint32_t words);

// A 1032-byte EP2 packet carrying two register writes, MOX clear and zero transmit samples. Returns its length, or
// 0 if cap is too small or either register is not one of the receive registers above or the relays' read
// (hl2_n2adr_readback_register()), or is register 0x00 with a
// bit hl2_config_register() does not make: [16] is the PA's EER mode, and [11] hands the fan's pin to band volts,
// which takes the gateware's over-temperature cut-out with it (control.v:600-645).
size_t hl2_encode_control_packet(uint32_t sequence, const Hl2Register& first, const Hl2Register& second,
                                 uint8_t* out, size_t cap);

// ---- Downstream: transmit --------------------------------------------------------------------------------------

constexpr int HL2_TX_SAMPLES_PER_PACKET = 126;  // 63 a frame, each 16-bit L, R, I, Q (dsopenhpsdr1.v:327-370)
constexpr int HL2_TX_DRIVE_STEPS = 16;          // the AD9866's transmit gain: step 15 is full, each step down 0.5 dB
constexpr int HL2_TX_HANG_NEVER = 31;           // "saturated": PTT then drops only on command (radio.v:938)

// Register 0x01: the transmit NCO, in hertz (radio.v:254). False above 38.4 MHz.
bool hl2_tx_nco_register(uint32_t hz, Hl2Register* out);

// Register 0x09 with the PA on [19] and the drive step in [31:28] (control.v:211-214, ad9866ctrl.v:134), and
// nothing else: no VNA mode [23], no tune request [20], the T/R relay left to the gateware [18]. With the PA on,
// the board's RF switch stays on the PA's path in receive as well (control.v:365), as it does for every client
// that transmits. False for a step outside 0..15.
bool hl2_tx_drive_register(int step, Hl2Register* out);

// Register 0x17: how many milliseconds of samples the HL2 gathers before it starts playing them [6:0], and how
// long it stays keyed once they run out [12:8] (radio.v:954-956, :1001, :1037). Both outlast a client, so a
// station that transmits writes its own. False for a latency outside 1..127 or a hang outside 1..30: 31 is
// HL2_TX_HANG_NEVER, which would leave the radio keyed when our samples stop.
bool hl2_tx_buffer_register(int latency_ms, int hang_ms, Hl2Register* out);

// Register 0x0e: the receiver's gain while the HL2 transmits, -12..+48 dB, with its enable [15] and direct mode
// [14] (ad9866.v:137-148). Without it the gain stays where receive has it, into a receiver that hears its own
// transmitter. False outside that range.
bool hl2_tx_lna_register(int gain_db, Hl2Register* out);

// The N2ADR low-pass bit (as in hl2_n2adr_receive_filters()) for a transmission occupying low_hz..high_hz, or 0
// when no one filter covers it: every low-pass is built for the bands it is named for, so a signal below them
// leaves its second harmonic inside the passband and one above them is cut off. 160 m 1.8-2.0 MHz, 80 m 3.5-4.0,
// 60/40 m 5.25-7.3, 30/20 m 10.1-14.35, 17/15 m 18.068-21.45, 12/10 m 24.89-29.7. A filter, not a licence: where
// in a band one may transmit is the operator's to know.
uint8_t hl2_n2adr_transmit_filter(uint32_t low_hz, uint32_t high_hz);

// Where a carrier wide_hz wide, asked for at `hz`, sits so that one low-pass covers it: from `hz` up, or, where
// that runs over the top of what a filter is built for (a band's upper edge), from wide_hz below `hz` up to it.
// Its lower edge, or 0 when neither is covered: no carrier goes out there. For an SWR sweep's points, which are
// asked for by frequency and include both edges of a band.
uint32_t hl2_n2adr_carrier_low_hz(uint32_t hz, uint32_t wide_hz);

// Whether a transmission occupying low_hz..high_hz may go out with the filter byte `in_line` applied: only when
// the one low-pass in line is the one built for it. A low-pass for a higher band, which is what receivers on two
// bands leave in line, passes the lower band's harmonics, so a signal on the lower band is refused. The
// high-pass bit does not matter: the board takes it out while the HL2 transmits (hl2_n2adr_receive_filters()).
bool hl2_n2adr_may_transmit(uint8_t in_line, uint32_t low_hz, uint32_t high_hz);

// A 1032-byte EP2 packet carrying two register writes and, when iq is not null, HL2_TX_SAMPLES_PER_PACKET
// transmit samples (I then Q, 16-bit) with MOX set in both frames. With iq null it is hl2_encode_control_packet()
// with the transmit registers allowed: MOX clear, samples zero. There is no keying without samples: the HL2 only
// takes a frame's samples when its MOX is set, and stays keyed only while samples arrive (dsopenhpsdr1.v:351-370,
// radio.v:1030-1047), so a packet of zeros with MOX set is how a transmission is led in and tailed off.
// Returns the length, or 0 if cap is too small or a register is neither a receive register nor one made by the
// four functions above (register 0x09 with any other bit, register 0x17 with a hang of 31, register 0x39).
size_t hl2_encode_tx_packet(uint32_t sequence, const Hl2Register& first, const Hl2Register& second,
                            const int16_t* iq, uint8_t* out, size_t cap);

// ---- The N2ADR's relays, read back ---------------------------------------------------------------------------
//
// NOT RUN ON A RADIO, AND NOTHING SENDS IT YET (docs/roadmap/several-channels.md, Later: a reply on any band an HL2
// listens to moves the low-pass for the transmission). Written from the gateware's source at 883a338 (74.2).
//
// The N2ADR's relays are the pins of an MCP23008 at 0x20 on the HL2's second I2C bus, which the gateware writes
// from register 0x00's filter byte (hl2_config_register()). A command to register 0x3d reads that bus: C1 0x07
// (0x06 would write), the chip's address in C2, the chip's register in C3 (i2c_bus2.v:182-189), four bytes read
// from there, the first in C4 (:287-306). From the chip's register 0x09 those are its pins (C4), its output latch
// (C3) and, its register pointer having wrapped, its direction (C2) and polarity (C1), both 0x00 on this board.
// The pointer's wrap is from the chip's datasheet: a bench step.

// The read, and the only command to an I2C bus either encoder will send: it writes nothing to any chip.
void hl2_n2adr_readback_register(Hl2Register* out);

struct Hl2Status;

enum class Hl2Readback : uint8_t {
    NotAnAnswer,  // a status word, or an answer to another command
    Dropped,      // the request's own bytes came back: the read met the gateware's filter write and was not made
                  // (i2c_bus2.v:151, :190-208). Ask again
    Differs,      // the chip answered, or the bus read as something with no chip there (the gateware ignores a
                  // missing acknowledge), and its pins or its latch are not the byte
    Matches,      // pins and latch are the byte, every pin an output: the chip holds it and drives it. Not that a
                  // contact moved
};
// What one upstream frame's status says of the relays, against the filter byte last sent in register 0x00.
Hl2Readback hl2_n2adr_readback_check(const Hl2Status& status, uint8_t n2adr);

// ---- Upstream: receive packets ---------------------------------------------------------------------------------

// C0..C4 of one upstream frame (control.v:466-475).
struct Hl2Status {
    bool ptt;                  // C0[0]
    bool command_response;     // C0[7]: a reply to a command on port 1025, not a status word
    uint8_t address;           // status: C0[4:3], 0..3; command response: C0[6:1]
    uint8_t data[4];           // C1..C4
};

// What the status words say, accumulated over frames; each address fills its own fields.
struct Hl2Telemetry {
    uint8_t seen;              // bit n set once address n has been applied
    bool ptt;                  // from every status word
    bool adc_clipped;          // address 0, C1[0]: the ADC clipped in the last interval
    bool tx_inhibited;         // address 0, C1[1] clear
    bool tx_fifo_recovery;     // address 0, C3[7]: the transmit FIFO ran empty or overflowed between two samples.
                               // Set whenever nothing is being sent, so it means something only while keyed
                               // (fifos.v:95-116)
    uint8_t tx_fifo_count;     // address 0, C3[6:0]: samples waiting, in units of 32 (hl2_tx_fifo_samples())
    uint8_t gateware_major;    // address 0, C4
    uint16_t temperature_code; // address 1: the last reading that was not 0; 0 until there is one
    uint16_t forward_code;
    uint16_t reverse_code;     // address 2
    uint16_t bias_code;
};

struct Hl2RxPacket {
    uint32_t sequence;
    Hl2Status status[2];       // one per frame
    int samples;               // per receiver, both frames
};

// Samples per receiver in one frame: floor(504 / (6 N + 2)). 0 for N outside 1..HL2_MAX_RECEIVERS.
int hl2_samples_per_frame(int receivers);

// Parses an EP6 packet for the given receiver count. I/Q goes to iq as signed 24-bit values, sample by sample, and
// within a sample receiver by receiver, I then Q: iq needs 2 * receivers * 2 * hl2_samples_per_frame() entries. The
// 16-bit microphone word (zeros on an HL2) is skipped. False on a wrong length, header or frame sync, a bad
// receiver count, or too small an iq; then out and iq are not to be used.
bool hl2_parse_rx_packet(const uint8_t* data, size_t len, int receivers, Hl2RxPacket* out, int32_t* iq,
                         size_t iq_cap);

// Folds one status word into telemetry. A command response changes nothing but ptt.
void hl2_apply_status(const Hl2Status& status, Hl2Telemetry* telemetry);

// Samples waiting in the transmit FIFO, of the 4,096 it holds (85 ms): the count is its top seven bits.
int hl2_tx_fifo_samples(const Hl2Telemetry& telemetry);

// Watts from a forward or reverse power code, by the N2ADR board's own calibration: the ten points its designer
// measured on the E3 board, from 2.6 mW to 5.0 W, as Quisk publishes them (quisk_conf_defaults.py, HL2FilterE3),
// with volts taken as linear between two of them. The detector is a diode: a square law through the top point
// reads a quarter low at 0.1 W. Over the top point, code 3,383, Quisk has no measurement either and takes power
// as the code squared, as this does. Not checked against a wattmeter on this unit. The code may be
// a mean of readings.
float hl2_power_watts(float code);

// The standing-wave ratio from the two power codes, whichever way round the sense transformer is wired: each is
// taken to watts, the larger is forward, and the reflection coefficient is sqrt(P_rev / P_fwd). 1.0 for no
// reverse reading; capped at 99.9, which is also the answer for no forward one.
float hl2_swr(float code_a, float code_b);

// Amps the PA draws, from the bias code: 3.26 V across the 12-bit range, a sense amplifier of 50 on 0.04 ohms, and
// the 1000 / 1270 divider ahead of the ADC (docs/architecture/hl2.md, Facts).
float hl2_pa_current_a(float code);

// ---- Sequence gaps (docs/roadmap/hl2-support.md, Receive) ----------------------------------------------------------------------------

// Upstream sequence numbers, packet by packet. The first packet seen sets the start; a later one that is not the
// next counts the packets between as lost; one at or behind the expected number (a duplicate or a reordered
// packet) is counted and otherwise ignored. The HL2 counts in 20 bits and sends them in the 32-bit field
// (usopenhpsdr1.v:89), so arithmetic wraps at 2^20: compared as 32 bits, its wrap to 0 after 1,048,576 packets
// (45.6 min of one receiver) read as a million behind, every later packet as late, and no control packet went
// back until the HL2's watchdog stopped the stream.
constexpr uint32_t kHl2SequenceMask = (1u << 20) - 1;

struct Hl2SequenceTracker {
    bool started;
    uint32_t expected;
    uint32_t gaps;          // places where packets went missing
    uint32_t lost;          // packets missing in all
    uint32_t out_of_order;  // duplicates and late arrivals
};

// Notes one sequence number; returns how many packets were lost just before it (0 for the expected one, a
// duplicate or a late one), so the caller can zero-fill that many packets' samples.
uint32_t hl2_sequence_note(Hl2SequenceTracker* tracker, uint32_t sequence);

// ---- Addresses -------------------------------------------------------------------------------------------------

// The link-local address 169.254.MAC[15:8].MAC[7:0], as the HL2 computes its own with no DHCP lease
// (rtl/ethernet/network.v:182). For our own boards pass avoid_reserved: RFC 3927 reserves 169.254.0.x and
// 169.254.255.x, which then become 169.254.1.x and 169.254.254.x. The HL2 itself does not avoid them.
void hl2_link_local_ipv4(const uint8_t mac[6], bool avoid_reserved, uint8_t out[4]);
