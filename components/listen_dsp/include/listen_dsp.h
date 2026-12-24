// Listen: hearing a band, not decoding it (docs/architecture/listen.md). From one wide complex I/Q stream, two
// things:
//
//   * a waterfall row: the power across a span of the stream, a byte a bin, and
//   * one channel of audio: a single sideband of a carrier anywhere in the stream, levelled and companded to a
//     byte a sample.
//
// A sideband's audio is components/iq_frontend's channel, the one FT8 is decoded from: 150 to 2,850 Hz of the
// chosen sideband, at 6 kHz. Upper sideband is that front end as it is; lower is the same front end on the
// stream mirrored about its centre. CW is a sideband with the carrier put a pitch away from the signal, and its
// narrow filter is the listener's (the page's).
//
// AM is a channel of its own, since a broadcast is wider than speech on a sideband: 100 to 4,500 Hz at 12 kHz,
// from both sidebands once a loop has locked to the station's carrier, and from the upper one against the
// dial's carrier until then (the wide channel, below).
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

#define LISTEN_AUDIO_RATE_HZ 6000  // a sideband's
#define LISTEN_AM_RATE_HZ 12000    // AM's
#define LISTEN_AUDIO_TURN_HZ 3000   // a carrier moved no further than this is the dial turned on the same signal

// What is heard of the carrier. The numbers are the wire's (porta_proto.h, porta_listen_t's side).
typedef enum {
    LISTEN_SIDE_UPPER = 0,
    LISTEN_SIDE_LOWER = 1,
    LISTEN_SIDE_AM = 2,
} listen_side_t;
#define LISTEN_SIDES 3

// The audio's rate for a side: LISTEN_AM_RATE_HZ for AM, LISTEN_AUDIO_RATE_HZ for a sideband.
uint32_t listen_audio_rate_hz(uint8_t side);

// The wide channel, AM's: the stream mixed down from the carrier and halved to 12 kHz, both sidebands of it out
// to 5 kHz; a phase-locked loop that turns it so the station's own carrier stands still; then the upper
// sideband alone, 100 to 4,500 Hz, and beside it both sidebands, the real part, low-passed at 4,500 Hz; the
// two mixed by whether the loop is locked; and a high-pass that takes the carrier itself out.
//
// Locked, this is a synchronous detector: both sidebands, 3 dB more of the station over the noise, a station
// off the dial's frequency heard at its true pitch, and a carrier that fades not distorting the audio as an
// envelope detector's does. Unlocked (no carrier, or one too weak or too far off) it is the upper sideband
// against the dial, which needs no carrier at all.
//
// 4,500 Hz and not more: on shortwave the next station's carrier is 5 kHz away, and would be a whistle.
// 100 Hz and not less: the filter that keeps the other sideband out is as long as its low edge is sharp, and at
// 100 Hz it is 219 taps at 12 kHz. Designed for 60 dB, well under the byte's own noise.
#define LISTEN_WIDE_STAGES_MAX 5          // 384 kHz to 12 kHz
#define LISTEN_WIDE_HALFBAND_TAPS_MAX 47
#define LISTEN_WIDE_CHANNEL_TAPS_MAX 219
#define LISTEN_WIDE_SHIFT_PERIOD 120      // 2,300 Hz at 12 kHz is 23/120 of a turn a sample
#define LISTEN_WIDE_LOW_HZ 100
#define LISTEN_WIDE_HIGH_HZ 4500

typedef struct {
    int taps;      // 4k + 3
    float center;  // the middle tap
    float side[(LISTEN_WIDE_HALFBAND_TAPS_MAX + 1) / 4];  // taps at offsets 1, 3, ... from the middle
    iq_frontend_complex_t line[2 * LISTEN_WIDE_HALFBAND_TAPS_MAX];  // each sample written twice
    int pos;
    int skip;      // 1: the next input completes a pair and yields an output
} listen_halfband_t;

typedef struct {
    uint32_t rate_hz;
    bool negate_q;
    int stages;
    // The mixer: a 32-bit phase, read exactly every 256 samples and rotated in float between (as iq_frontend's).
    uint32_t nco_step;
    uint64_t count;
    iq_frontend_complex_t nco;
    iq_frontend_complex_t nco_rotate;
    listen_halfband_t halfband[LISTEN_WIDE_STAGES_MAX];
    // The sideband's filter at 12 kHz: symmetric, about the middle of the audio's band.
    int channel_taps;
    float channel[(LISTEN_WIDE_CHANNEL_TAPS_MAX + 1) / 2];  // the middle tap, then each side's
    iq_frontend_complex_t channel_line[2 * LISTEN_WIDE_CHANNEL_TAPS_MAX];
    int channel_pos;
    int shift_index;
    float shift_cos[LISTEN_WIDE_SHIFT_PERIOD];
    float shift_sin[LISTEN_WIDE_SHIFT_PERIOD];
    // The loop: e^{-j theta}, kept as a phasor and turned a little each sample.
    iq_frontend_complex_t pll;
    float pll_omega;    // the carrier's frequency off the dial, in radians a sample
    float pll_alpha, pll_beta, pll_omega_max, pll_leak;
    iq_frontend_complex_t near;  // the turned channel within PLL_RANGE_HZ or so of 0 Hz: what the loop steers by
    float near_step;
    float amp;          // the channel's level: the size of the real part within the audio's width, averaged
    float carrier;      // the carrier's: the real part of the turned channel, averaged
    float average;      // what a sample adds to either average
    bool locked;
    float both;         // 0: the upper sideband alone; 1: both. Slews between, so a lock is not a click
    float both_step;
    // The lean: which sideband is heard alone, when the other has a neighbour's in it.
    float lean_b0, lean_a1, lean_a2;  // a high-pass, a section for each sideband
    float lean_u1, lean_u2, lean_l1, lean_l2;
    float over_upper, over_lower;     // each sideband's power over the high-pass, averaged
    float lean_average;
    int lean_to;        // -1: the lower sideband alone; 0: both; 1: the upper alone
    float lean;         // where the audio is between them, slewing toward lean_to
    float lean_step;
    uint32_t lean_hold, lean_hold_all;  // samples a lean still lasts with no sign of its cause
    uint32_t lean_wait, lean_wait_all;  // samples after a lock before the sidebands are compared
    // Both sidebands: a real low-pass as long as the sideband's filter, so the two paths are the same age.
    float dsb[(LISTEN_WIDE_CHANNEL_TAPS_MAX + 1) / 2];
    float dsb_line[2 * LISTEN_WIDE_CHANNEL_TAPS_MAX];
    // The high-pass after them: one second-order section.
    float hp_b0, hp_a1, hp_a2;
    float hp_z1, hp_z2;
} listen_wide_t;

typedef struct {
    iq_frontend_t frontend;  // a sideband's channel
    listen_wide_t wide;      // AM's
    float envelope;  // the audio's recent peak, before the gain
    float decay;     // the envelope's fall a sample
    float gain;      // the gain applied to the last sample
    float rise;      // the gain's climb a sample toward its target
    uint32_t find;   // the last of a settle's samples, whose peak is the level begun with
    uint32_t settle; // samples still silent, while the level is found
    bool negate_q;   // the stream's, as given to listen_audio_init()
    uint8_t side;    // listen_side_t
    uint32_t rate_hz;    // the stream's
    int32_t carrier_hz;  // from the stream's centre
} listen_audio_t;

// The audio of a carrier carrier_hz from the stream's centre (negative: below it): its upper sideband, its
// lower, or as AM. False where the stream cannot hold it (the rate, or a carrier whose audio passes half the
// rate). Calls libm.
bool listen_audio_init(listen_audio_t* audio, uint32_t rate_hz, bool negate_q, int32_t carrier_hz, uint8_t side);

// Moves the carrier of an audio already running, keeping its side. Moved no further than
// LISTEN_AUDIO_TURN_HZ, as a dial being turned does, it keeps its level too: the gain does not start again, so
// a turn is heard as the pitch moving and not as a thump. Moved further it is on another signal, and finds its
// level as a start does. False, and the audio is as it was, where the stream cannot hold the new carrier.
// Calls libm.
bool listen_audio_retune(listen_audio_t* audio, int32_t carrier_hz);

// Has the audio find its level as a start does. For what listen_audio_retune() cannot see: the stream's own
// centre moved, so the same carrier_hz is another signal, and the radio's samples jumped on the way there.
void listen_audio_settle(listen_audio_t* audio);

// AM alone: whether the loop is locked to a carrier, so that both sidebands are heard.
bool listen_audio_locked(const listen_audio_t* audio);

// Which sideband AM is heard by: 0 both, 1 the upper alone, -1 the lower alone. Locked, it leaves a sideband
// that holds much more than the other does above 3 kHz, which is the next station's, 5 kHz that side.
int listen_audio_lean(const listen_audio_t* audio);

// Samples listen_audio_process() may write for this many frames.
size_t listen_audio_capacity(const listen_audio_t* audio, size_t frames);

// Takes interleaved I/Q frames and writes the audio they complete, a mu-law byte (G.711) a sample at its side's
// rate (listen_audio_rate_hz()). Returns the number written, or -1 where cap is under listen_audio_capacity().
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
