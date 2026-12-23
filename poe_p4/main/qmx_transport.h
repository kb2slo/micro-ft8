#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "porta_proto.h"
#include "rx_placement.h"

#ifdef __cplusplus
extern "C" {
#endif

// Starts usb_lib_task (USB Host + CDC-ACM event pump) and uac_lib_task (UAC
// open/settle/start, queue-woken), then polls for the QMX (VID:0x0483
// PID:0xA34C) on the Host port -- one composite device, two class drivers on
// the same usb_host_install() (docs/architecture/main_board.md (P4 (M5Stack Unit PoE-P4, U213)): "the QMX ISO split" FIFO tuning so UAC can attach without
// reinstalling the host). The events pump must never
// block on UAC start. Once open, radio_control's cat_cdc_ready()/cat_cdc_send()
// (radio_transport.h) and this file's qmx_audio_* below start working.
void qmx_transport_start(void);

// True once the QMX's UAC RX (microphone) interface is open and streaming.
bool qmx_audio_ready(void);

// ft8_audio_pipeline_config_t's read/should_stop callbacks -- pass these
// directly. `ctx` is unused (nullptr is fine).
int qmx_audio_read_ft8_samples(void *ctx, float *const *out, int n_channels, int max_samples);
// The placement the read fills (qmx_rx_place(), qmx_iq_channel.h): each channel's centre in the I/Q. Set
// before a pipeline run starts; the read sets every channel's front end up from it.
void qmx_audio_set_placement(const RxPlacement* placement);
bool qmx_audio_should_stop(void *ctx);

// Listen (docs/architecture/listen.md): the radio's audio goes to Listen's task and FT8's ingest reads none
// until it is given back. `want` is what to hear, every time; nullptr gives the audio back. False when the
// radio's audio is not open. The radio is tuned by the caller, by CAT: the stream's centre is the QMX's LO,
// kQmxIqLoBelowDialHz below the dial (qmx_iq_channel.h).
bool qmx_transport_listen(const porta_listen_t* want);
bool qmx_transport_listen_on(void);

// ft8_audio_pipeline_config_t::take_frontend_us: the front end's time since the last call.
uint32_t qmx_audio_take_frontend_us(void *ctx);

#ifdef __cplusplus
}
#endif
