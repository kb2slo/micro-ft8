#pragma once

#include <cstdint>

#include "hl2_proto.h"
#include "sdkconfig.h"

// The HL2 as a radio the station transmits with: its radio_control table, and the one transmission session the
// HL2's task feeds packet by packet (hl2_radio.cpp; docs/architecture/hl2.md, Transmit and Safety). In a
// build with CONFIG_HL2_TRANSMIT off nothing here is registered or called, and the HL2 receives only.

// Whether this build can transmit on an HL2. A constant, so that where it is false the compiler drops every call
// below and the linker everything behind them: the image then holds no code that can key an HL2, which `nm` on
// the ELF shows (docs/architecture/hl2.md, Safety).
#ifdef CONFIG_HL2_TRANSMIT
constexpr bool kHl2TransmitBuilt = true;
// The most this build asks an HL2 for, whatever the station's setting says (docs/architecture/hl2.md, Safety, 3).
constexpr int kHl2TxMaxMilliwatts = CONFIG_HL2_TX_MAX_MILLIWATTS;
#else
constexpr bool kHl2TransmitBuilt = false;
constexpr int kHl2TxMaxMilliwatts = 0;
#endif

// Registers the HL2's table with radio_control. Main loop; once is enough, more is harmless. Nothing unless
// transmit is built.
void hl2_radio_start(void);

// ---- For the HL2's task (hl2_transport.cpp), and only where transmit is built --------------------------------

// The drive, buffer and keyed-gain registers, and the transmit NCO: on the dial of the transmission begun
// last (a stopped one is still ramping down there), or the station's before any. False when one cannot be made (a
// dial above the HL2's range): the packet is then receive's alone, with no transmit register in it.
bool hl2_radio_registers(uint32_t station_dial_hz, Hl2Register* tx_nco, Hl2Register* drive, Hl2Register* buffer,
                         Hl2Register* tx_lna);

// Once for every downstream packet, with the telemetry as it stands and the N2ADR filter byte known to be in line
// (0 while it is moving: hl2_filter_seq_in_line()). True: the packet is keyed, and iq holds its
// HL2_TX_SAMPLES_PER_PACKET samples. `busy`: a transmission is armed or keyed after this packet.
bool hl2_radio_packet(int64_t now_us, const Hl2Telemetry& telemetry, uint8_t filters_in_line, int16_t* iq, bool* busy);

// The stream started, or stopped, or can carry no transmission just now: one under way ends with it, and the
// radio is not ready until hl2_radio_packet() is next given a temperature.
void hl2_radio_stream(bool up);

// What the last transmission read, in milliwatts, when it read low on the band the station is on at the level it
// holds: full scale would give under kHl2TxFullLeastMilliwatts, so the output is not held to the setting
// (hl2_tx.h, Hl2TxLevels). 0 when it read as it should, before any transmission there, and in a build that does
// not transmit.
int hl2_radio_tx_low_mw(void);
