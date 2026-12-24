// Listen: hearing a band, not decoding it (docs/architecture/listen.md). From one wide complex I/Q stream, two
// things:
//
//   * a waterfall row: the power across a span of the stream, a byte a bin, and
//   * one channel of audio: a single sideband of a carrier anywhere in the stream, at 6 kHz, levelled and
//     companded to a byte a sample.
//
// The audio is components/iq_frontend's channel, the one FT8 is decoded from: 150 to 2,850 Hz of the chosen
// sideband. Upper sideband is that front end as it is; lower is the same front end on the stream mirrored about
// its centre. CW is a sideband with the carrier put a pitch away from the signal, and its narrow filter is the
// listener's (the page's), so nothing here knows a mode.
//
// State lives in the caller's structs: no statics, no heap. Any block size may be passed in.

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "iq_frontend.h"

#ifdef __cplusplus
extern "C" {
#endif

// ---- The waterfall ----------------------------------------------------------------------------------------------

#define LISTEN_FFT_SIZE 8192   // 47 Hz a bin at 384 kHz, 6 Hz at 48 kHz
#define LISTEN_ROW_BINS_MAX 1024

// A row's byte is power in half-decibel steps above LISTEN_ROW_FLOOR_DB, where 0 dB is a full-scale tone:
// byte = 2 * (dB - floor), so 0 is the floor or less and 255 is -7.5 dBFS or more.
#define LISTEN_ROW_FLOOR_DB (-135.0f)
#define LISTEN_ROW_STEPS_PER_DB 2.0f

typedef struct {
    uint32_t rate_hz;
    bool negate_q;
    uint32_t period;  // frames from the start of one block to the start of the next; at least LISTEN_FFT_SIZE
    uint32_t pos;     // frames into the period
    bool ready;       // a whole block is held and no row has been made from it
    float re[LISTEN_FFT_SIZE];
    float im[LISTEN_FFT_SIZE];
    float cos_table[LISTEN_FFT_SIZE / 2];  // cos(2 pi k / N), the transform's and the window's
    float sin_table[LISTEN_FFT_SIZE / 2];
} listen_spectrum_t;

// A block every 1 / rows_per_second of the stream at rate_hz, or back to back where that is under a block.
// negate_q: the stream's Q has the other sign (the HL2's, docs/architecture/hl2.md, Receive). Calls libm.
void listen_spectrum_init(listen_spectrum_t* spectrum, uint32_t rate_hz, bool negate_q, uint32_t rows_per_second);

// Takes interleaved I/Q frames. True once a whole block is held: listen_spectrum_row() is then due, and what
// arrives before it is called is not kept.
bool listen_spectrum_feed(listen_spectrum_t* spectrum, const float* iq, size_t frames);

// Makes `bins` bytes (up to LISTEN_ROW_BINS_MAX) of the held block, covering lo_hz to hi_hz against the stream's
// centre, lo_hz first: each byte the strongest of the transform's bins it covers, so a narrow carrier is not
// averaged away in a wide view. A byte whose frequencies the stream does not hold (past half the rate) is 0.
// The block is transformed in place, once, by the first call after it filled: a second call reads the same
// transform, so one block can serve two views. False with no block held.
bool listen_spectrum_row(listen_spectrum_t* spectrum, int32_t lo_hz, int32_t hi_hz, uint8_t* row, int bins);

// The block is done with: the next is gathered when its period comes round.
void listen_spectrum_release(listen_spectrum_t* spectrum);

// ---- The audio --------------------------------------------------------------------------------------------------

#define LISTEN_AUDIO_RATE_HZ 6000
#define LISTEN_AUDIO_TURN_HZ 3000  // a carrier moved no further than this is the dial turned on the same signal

typedef struct {
    iq_frontend_t frontend;
    float envelope;  // the audio's recent peak, before the gain
    float decay;     // the envelope's fall a sample
    float gain;      // the gain applied to the last sample
    uint32_t settle; // samples still silent, while the level is found
    bool negate_q;   // the stream's, as given to listen_audio_init()
    bool lower;      // the sideband
    int32_t carrier_hz;  // from the stream's centre
} listen_audio_t;

// One sideband of a carrier carrier_hz from the stream's centre (negative: below it): the upper, or with `lower`
// the lower. False where the stream cannot hold it (the rate, or a carrier whose sideband passes half the rate).
// Calls libm.
bool listen_audio_init(listen_audio_t* audio, uint32_t rate_hz, bool negate_q, int32_t carrier_hz, bool lower);

// Moves the carrier of an audio already running, keeping its sideband. Moved no further than
// LISTEN_AUDIO_TURN_HZ, as a dial being turned does, it keeps its level too: the gain does not start again, so
// a turn is heard as the pitch moving and not as a thump. Moved further it is on another signal, and finds its
// level as a start does. False, and the audio is as it was, where the stream cannot hold the new carrier.
// Calls libm.
bool listen_audio_retune(listen_audio_t* audio, int32_t carrier_hz);

// Has the audio find its level as a start does. For what listen_audio_retune() cannot see: the stream's own
// centre moved, so the same carrier_hz is another signal, and the radio's samples jumped on the way there.
void listen_audio_settle(listen_audio_t* audio);

// Samples listen_audio_process() may write for this many frames.
size_t listen_audio_capacity(const listen_audio_t* audio, size_t frames);

// Takes interleaved I/Q frames and writes the audio they complete, a mu-law byte (G.711) a sample at
// LISTEN_AUDIO_RATE_HZ. Returns the number written, or -1 where cap is under listen_audio_capacity().
//
// Levelled first: the gain follows the audio's own peak, down at once and back up over seconds, so speech and
// the band's noise both fill the byte. What it was before the gain is listen_audio_level_db(). The first fifth
// of a second after a start is silence, while the level is found from the signal and not from the start.
int listen_audio_process(listen_audio_t* audio, const float* iq, size_t frames, uint8_t* ulaw, size_t cap);

// The audio's recent peak before the gain, in dB against full scale; -200 with none yet.
float listen_audio_level_db(const listen_audio_t* audio);

uint8_t listen_ulaw_encode(int16_t sample);
int16_t listen_ulaw_decode(uint8_t byte);

#ifdef __cplusplus
}
#endif
