#pragma once

#include <cstdint>

#include "station_channel.h"

// P4-only helpers owned by porta_host.cpp (station seed + Operate ticks).

void porta_p4_station_boot(void);
// The decode pipeline could not start (no RAM for the waterfall): the radio is up and nothing
// decodes. Shown on the phone as decoding=0 in the config snapshot.
void porta_p4_set_decode_failed(bool failed);
void porta_p4_adif_register(void);
int porta_p4_station_freq_hz(void);
// Push the Station band to the VFO. nullptr on success, else why not.
const char *porta_p4_sync_vfo(const char *reason);
int porta_p4_station_offset_hz(void);
int porta_p4_station_offset_src(void);  // 0=RANDOM, 1=CURSOR, 2=RX
bool porta_p4_station_call_ok(void);  // a callsign we may transmit under (tx_call_ok(), tx_ready.h)
// The attached radio said who it is: true when the station's settings switched to that radio's own
// (station_storage_identify()), the VFO moved with them.
bool porta_p4_radio_identified(const char *identity);
int porta_p4_station_radio(void);  // Station's radio= (kStationRadioQmx, kStationRadioHl2)
bool porta_p4_tune_active(void);  // Tune is keying the radio (it never sets tx_active)
// The one stop control (Port A TX_CANCEL): the transmission, Tune, an amplifier prime and an SWR sweep. Main loop.
void porta_host_tx_cancel(void);
bool porta_p4_station_amp_swr_guard(void);  // handle the QMX's SWR-protection trips
// The operating band's plan: the radio's dial and the channels heard there (station_plan(), station_channel.h). Main loop.
StationPlan porta_p4_station_plan(void);
// Every band's channels as the list the radio's source places, the operating band's first; returns how many.
// Main loop.
int porta_p4_rx_plan(RxChannel *out, int max);
// The station's dials now: the operating band's plan and the dial the radio reports
// (station_channel.h). Main loop.
StationDials porta_p4_station_dials(void);
// Why the station does not key on the band `dial_hz` is in: "20m is receive only" (the operator's rx_only_bands),
// or null when it may. Every transmission asks: a CQ, a reply, Tune, a sweep, a prime, and tx_start() itself.
const char *porta_p4_station_rx_only_refusal(uint32_t dial_hz);
// The amplifier prime (docs/architecture/radio.md, Prime an RF-sensing amplifier on a band change). The armed
// transmission is on `dial_hz`: when the amplifier is on another band and `slot_ms` (into the 15 s slot) is the
// slot's quiet end (amp_band_prime_quiet()), prime it now, ahead of the slot the transmission is in.
void porta_p4_amp_prime_ahead(uint32_t dial_hz, int slot_ms);
// A transmission on `dial_hz` is due: prime the amplifier first when it is on another band, which the quiet end
// was too early for. True while that prime runs; the transmission then starts late in its slot.
bool porta_p4_amp_prime_before_tx(uint32_t dial_hz);
// RF went out on `dial_hz` (a transmission or Tune): the amplifier is on that band now.
void porta_p4_amp_rf_on(uint32_t dial_hz);
// The band the amplifier was last put on, AMP_BAND_PRIME_NONE (-1) before any: for a trip's log line.
int porta_p4_amp_primed_band(void);
int porta_p4_station_tx_min_delay_ms(void);  // least TX;-to-first-RF gap, 0..500
// The output an HL2 is asked for, in milliwatts: the station's setting, under this build's cap
// (station_hl2_power_in_force()). 0 in a build that does not transmit on one. Main loop.
int porta_p4_station_hl2_power_mw(void);
void porta_p4_companion_status_tick(void);
void porta_p4_tx_hud_tick(void);
void porta_p4_radio_push_tick(void);
// Gives the radio back from Listen once its page has stopped asking (porta_host.cpp, Listen). Main loop.
void porta_p4_listen_tick(void);
