#pragma once

#include <cstddef>
#include <cstdint>

#include "porta_proto.h"
#include "rx_placement.h"

// The HL2 over the P4's Ethernet port (docs/architecture/hl2.md; hl2_transport.cpp). Receive, and in a build with
// CONFIG_HL2_TRANSMIT the packets of a transmission (hl2_radio.h).

// Active: finds the HL2 by discovery, streams one receiver at 48 kHz on the station's dial, and logs the stream's
// health every 15 s; its I/Q feeds decode (hl2_audio_*, below). The first activation brings up the EMAC and IP101 with a
// link-local address, which then stay up; it starts them on the HL2's own task and returns at once, since they take
// seconds. Inactive: sends stop and holds the stream off. Main loop only. False if the HL2 could not be started: its
// task, or Ethernet on an earlier activation (each logged). An Ethernet that fails on this activation is logged by the
// task and the HL2 stays off; it is not retried until the P4 restarts.
bool hl2_transport_set_active(bool active);

// The station's dial, in hertz: the receiver's NCO follows it, retuning a live stream, and the dial history notes
// it so each decode carries it. Main loop only (porta_host.cpp's sync_vfo, radio_select.cpp).
void hl2_transport_set_dial(uint32_t hz);

// The dial the receiver and its N2ADR filters are set for now. It follows hl2_transport_set_dial() within a
// packet, except that a change asked for under a transmission waits until the HL2 has played it out: the filter
// relays are not moved under RF. Any task.
uint32_t hl2_transport_dial(void);

// A transmission was begun that needs the N2ADR low-pass `tx_filter` (hl2_n2adr_transmit_filter()) in line within
// deadline_ms, when it is due to key. Where that is not receive's, the stream writes it, reads the relays back,
// and after the transmission holds, puts receive's back and reads that (hl2_filter_seq.h); the transmission's
// session is told at each packet which filter is known to be in line. Any task; the HL2's task acts on it at
// its next packet.
void hl2_transport_tx_filter(uint8_t tx_filter, int deadline_ms);
// No low-pass is moved, held or being put back: a transmission handed over now can have its own in line in time.
bool hl2_transport_filter_idle(void);

// ft8_audio_pipeline_config_t's callbacks for the HL2: 6 kHz audio from its I/Q through components/iq_frontend.
// Ready while a stream is arriving; read and the front ends run on the pipeline's ingest task.
bool hl2_audio_ready(void);
// The placement the next pipeline run reads (hl2_rx_place(), hl2_rx_frontend.h): each channel's receiver and its
// centre in that receiver's I/Q, where receiver 0's NCO sits against the dial, and where the others' sit
// (docs/architecture/hl2.md, Receive). Called before every run; it retunes the receivers, and a placement on
// another number of receivers restarts the stream.
void hl2_audio_set_placement(const RxPlacement* placement);
bool hl2_audio_should_stop(void* ctx);
int hl2_audio_read_ft8_samples(void* ctx, float* const* out, int n_channels, int max_samples);
uint32_t hl2_audio_take_frontend_us(void* ctx);

// What the transport knows of the HL2, for the app (porta_host.cpp's live status, `hl2=`): "off" (not the chosen
// radio), "nolink" (no Ethernet link), "silent" (link up, nothing answers), "busy" (it answers as streaming to
// another client, or answers ARP but not discovery), "found" (starting the stream), "streaming", or "lost" (it was
// streaming and stopped; kept until it is found again or known busy). Any task.
const char* hl2_transport_state_name(void);

// The ADC clipped with the LNA already at its floor, within the last 15 s: the slot bar's Overload cue. Any task.
bool hl2_transport_overloaded(void);
// The HL2's own temperature as its stream last reported it, in degrees C; 0 with no stream or no reading yet.
float hl2_transport_temperature_c(void);

// The MAC address the HL2 last answered discovery with this boot, as twelve hex digits: what tells it from another
// HL2, so the station's settings are kept by it (docs/architecture/radio.md, The radio's identity). False until an
// HL2 has answered. Any task.
bool hl2_transport_mac(char* out, size_t cap);

// The gateware version the HL2 last answered discovery with this boot (74.2 is 74 and 2), for the drawer, so a
// report names it (docs/architecture/hl2.md, Gateware). False until an HL2 has answered. Any task.
bool hl2_transport_gateware(unsigned* major, unsigned* minor);

// Listen (docs/architecture/listen.md): the HL2 leaves FT8's stream for one wide receiver, whose waterfall rows
// and one sideband's audio go to the sidekick as LISTEN messages, until told to stop with null, when FT8's
// stream comes back. Called again while on, it retunes; another rate restarts the stream. It waits for a
// transmission under way to end, and nothing it sends can key the radio. False where Listen's task could not be
// made. Main loop only.
bool hl2_transport_listen(const porta_listen_t* want);
// Listen is wanted: FT8's stream is off, or about to be. Any task.
bool hl2_transport_listen_on(void);
