// Listen for the simulated station (docs/architecture/listen.md): a made-up band, through the real receive
// DSP (components/listen_dsp), the real Port A messages and the sidekick's own ring, so the page under
// tools/serve_webapp_local.py --sim, and the browser tests, get what a station would send.
#pragma once

#include <cstdint>
#include <string>

// POST /api/listen: the body the sidekick takes. The reply is the JSON it would give.
std::string sim_listen_post(const std::string& body, bool radio_is_hl2);  // a QMX otherwise: 48 kHz alone

// GET /api/listen/data?since=&rows=: the bytes the sidekick would give.
std::string sim_listen_data(uint32_t since, uint32_t rows_since);

// Listen has the radio.
bool sim_listen_on();
