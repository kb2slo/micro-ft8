#pragma once

// Briefly keys the radio's Tune carrier so an RF-sensing amplifier can select its band before a
// transmission on a band other than its last RF's (docs/architecture/radio.md, Prime an RF-sensing
// amplifier on a band change).
// The caller requests work from any task; the main loop owns the calls to the radio.
// Any radio's: the carrier is the one Tune uses (radio_control_set_tune()), handed in
// as two calls, so nothing here knows which radio it is.

#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AMP_BAND_PRIME_PULSE_MS 500

typedef enum {
    AMP_BAND_PRIME_DONE,
    AMP_BAND_PRIME_ABORTED,
} amp_band_prime_event_kind_t;

typedef enum {
    AMP_BAND_PRIME_ABORT_CANCELLED,
    AMP_BAND_PRIME_ABORT_RADIO,  // the radio refused the carrier, or taking it off failed
    AMP_BAND_PRIME_ABORT_STALLED,
} amp_band_prime_abort_reason_t;

// The carrier: on, and off again. Neither waits on the radio beyond its own call. A key() that returns
// ESP_ERR_NOT_FINISHED keyed nothing, the radio still taking the band change that asked for the prime: it is
// asked again each tick, for a second at most.
typedef struct {
    esp_err_t (*key)(void);    // radio_control_set_tune(true, ...)
    esp_err_t (*unkey)(void);  // radio_control_set_tune(false, ...): sent after a key that failed, too
} amp_band_prime_io_t;

typedef struct {
    amp_band_prime_event_kind_t kind;
    amp_band_prime_abort_reason_t abort_reason;
} amp_band_prime_event_t;

typedef void (*amp_band_prime_event_fn)(const amp_band_prime_event_t* event, void* user);

typedef enum {
    AMP_BAND_PRIME_START_OK,
    AMP_BAND_PRIME_START_BUSY,
    AMP_BAND_PRIME_START_UNSUPPORTED,
} amp_band_prime_start_result_t;

// Any task: hands a request to the task calling amp_band_prime_tick(). `io`
// must remain valid for the run. `lead_ms` is how long after key() the radio's
// RF starts (tx_timing.h, tune_start_to_rf_ms()): the pulse is held that much
// longer, so the amplifier has AMP_BAND_PRIME_PULSE_MS of RF whatever the radio.
amp_band_prime_start_result_t amp_band_prime_request_start(
    const amp_band_prime_io_t* io, int lead_ms, amp_band_prime_event_fn on_event, void* user);

// Any task: ends a pending or active pulse. An active pulse is de-keyed by the
// next tick.
void amp_band_prime_request_cancel(void);

// True from an accepted request until the carrier has been taken off again.
int amp_band_prime_busy(void);
int amp_band_prime_active(void);

// No band primed yet, as at boot.
#define AMP_BAND_PRIME_NONE (-1)

// Whether a transmission due on `band` must prime first: priming is on and `band` is not the one the
// amplifier was last put on (`primed_band`: the band of the last RF, a prime, a transmission or Tune, or a
// prime tried where the radio has no carrier). AMP_BAND_PRIME_NONE, at boot or after a sweep, primes any band.
int amp_band_prime_needed(int enabled, int primed_band, int band);

// The quiet end of a 15 s slot, when a prime may key ahead of the transmission it is for: every FT8 and FT4
// signal of the slot is over (the last ends 13.14 s in at DT 0; from 13.7 s, one at DT +0.5 has too), and the
// pulse, keyed `lead_ms` before its RF, is off AMP_BAND_PRIME_QUIET_MARGIN_MS before the next slot begins.
// Keyed there it costs neither our receive nor anyone's signal; elsewhere in the slot the radio is deaf on every
// band while it is keyed, and the carrier lands on stations transmitting.
#define AMP_BAND_PRIME_SLOT_MS 15000
#define AMP_BAND_PRIME_QUIET_FROM_MS 13700
#define AMP_BAND_PRIME_QUIET_MARGIN_MS 100
int amp_band_prime_quiet(int slot_ms, int lead_ms);

// One state-machine step, making at most one call to the radio. Tick at least every
// 100 ms. A tick delayed by over a second while keyed de-keys and aborts.
void amp_band_prime_tick(int64_t now_ms);

#ifdef __cplusplus
}
#endif
