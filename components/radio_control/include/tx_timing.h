#pragma once

#include <stdint.h>

// When a CAT-tone TX (QMX) puts its tones on the air, relative to the slot.
// One home for the firmware (poe_p4/main/tx_scheduler.cpp) and the host model
// that tests it (tests/tx_e2e/tx_state_machine.cpp).
//
// TX; is sent at the slot boundary and keys PTT with no RF; RF starts on the
// first TA (docs/architecture/radio.md). Tone n then goes out at
// slot_start + kTxToneLeadMs + n * symbol: WSJT-X's own 0.5 s start, and the
// gap an amplifier keyed from the radio's PTT needs to switch before RF.
// The first TA is also never sooner than the operator's minimum TX delay after TX;
// returned (the tx_min_delay_ms setting, default 50 ms), however late the TX is
// armed: the amplifier needs that gap after PTT, not after the slot, or the radio's
// SWR protection can trip on the relay's switching transient. It is separate from the
// 0.5 s start, which is the convention and applies to every TX.
// After the last tone, TA0; keys down, kTxKeyUpTailMs later RX; releases PTT.

constexpr int kTxToneLeadMs = 500;
constexpr int kTxKeyUpTailMs = 50;

// When tone `tone_idx` is due.
inline int64_t tx_tone_time_ms(int64_t slot_start_ms, int tone_idx, int sym_ms, int lead_ms) {
    return slot_start_ms + lead_ms + (int64_t)tone_idx * sym_ms;
}

// The first tone of a TX keyed `slot_ms` into its slot. RF cannot start before
// slot_ms + min_delay_ms into the slot, and the tone sounding then is
// (slot_ms + min_delay_ms - lead_ms) / sym_ms. Keyed on the boundary this skips
// nothing; a TX keyed within lead_ms - min_delay_ms of it still skips nothing.
inline int tx_skip_tones(int slot_ms, int sym_ms, int lead_ms, int min_delay_ms) {
    const int first_rf_ms = slot_ms + min_delay_ms;
    return first_rf_ms <= lead_ms ? 0 : (first_rf_ms - lead_ms) / sym_ms;
}

// The earliest the first TA may go out, given when TX; returned.
// The same for a radio handed the whole waveform (radio_control_begin_cpfsk_tx(), an HL2), which cannot start
// inside a symbol: the first tone whose own time is still min_delay_ms away, sent whole.
inline int tx_skip_tones_whole(int slot_ms, int sym_ms, int lead_ms, int min_delay_ms) {
    const int first_rf_ms = slot_ms + min_delay_ms;
    return first_rf_ms <= lead_ms ? 0 : (first_rf_ms - lead_ms + sym_ms - 1) / sym_ms;
}

inline int64_t tx_first_rf_ms(int64_t keyed_ms, int min_delay_ms) {
    return keyed_ms + min_delay_ms;
}

// How long a radio is keyed before its first RF, whatever the radio: the operator's minimum TX delay, which is
// what an amplifier keyed from the radio needs, or what the radio needs for itself (radio_key_to_rf_ms: 0 for a
// QMX, 60 ms for an HL2), whichever is more. One rule, so a setting made for an amplifier holds on any radio.
inline int tx_key_to_rf_ms(int operator_delay_ms, int radio_key_to_rf_ms) {
    return operator_delay_ms > radio_key_to_rf_ms ? operator_delay_ms : radio_key_to_rf_ms;
}

// And the least gap from handing a radio a transmission to its first RF: that, after however long the radio
// takes from the hand-over to keying (radio_handover_ms: 0 for a QMX, which is keyed when TX; returns). This is
// the min_delay_ms of tx_skip_tones(), tx_skip_tones_whole() and tx_first_rf_ms().
inline int tx_start_to_rf_ms(int operator_delay_ms, int radio_key_to_rf_ms, int radio_handover_ms) {
    return tx_key_to_rf_ms(operator_delay_ms, radio_key_to_rf_ms) + radio_handover_ms;
}

// How long after a Tune carrier is asked for (radio_control_set_tune()) its RF starts. A radio handed the carrier
// as a waveform (radio_handover_ms over 0: an HL2) keys ahead of it by the same rule as a message. One with a Tune
// mode of its own (a QMX's MD8;) keys and sequences that itself: nothing here delays it, and 0 is the answer.
inline int tune_start_to_rf_ms(int operator_delay_ms, int radio_key_to_rf_ms, int radio_handover_ms) {
    return radio_handover_ms > 0 ? tx_start_to_rf_ms(operator_delay_ms, radio_key_to_rf_ms, radio_handover_ms) : 0;
}

// ---- A transmission on the FT4 channel beside FT8 (docs/roadmap/several-channels.md, row grqg) ----
// The QMX transmits at its dial plus the TA tone, and its dial is FT8's, so an FT4 transmission is FT8's dial
// plus FT4's dial offset plus the audio offset: 7,500 Hz on 20 m, measured on the air (docs/architecture/radio.md,
// TX timing on a QMX). The radio keys up on a TA under 10 Hz, so a channel below the dial cannot go out this way.
inline int tx_base_hz(int audio_offset_hz, int32_t dial_offset_hz) {
    return audio_offset_hz + (int)dial_offset_hz;
}

// The tones a transmission may use, base to top tone: none near the key-up threshold, none further from the
// dial than the far TA measured on the air reaches with room for every band's FT4 offset. A wild offset (a bug)
// never keys the radio somewhere odd. Not a band table: the frequency is the operator's.
constexpr int kTxToneMinHz = 100;
constexpr int kTxToneMaxHz = 10000;
inline bool tx_tones_in_range(int base_hz, float top_tone_hz) {
    return base_hz >= kTxToneMinHz && top_tone_hz <= (float)kTxToneMaxHz;
}

// Where a transmission goes (docs/architecture/radio.md, TX timing on a QMX): the dial the radio is set
// to for it, as a shift from the receive dial, and its base TA tone. A channel whose tones fit as a far TA tone
// from the receive dial goes out that way, unshifted (20 m's FT4). One that does not, such as 40 m's FT4,
// 26.5 kHz below FT8's dial, retunes: the dial moves to the channel's own for the transmission and back after
// RX;, as WSJT-X's Fake It does, and the base is the audio offset. A wild audio offset is still out of range
// either way, which the caller checks on base_hz.
struct TxPlan {
    int32_t dial_shift_hz;
    int base_hz;
};
inline TxPlan tx_plan(int audio_offset_hz, int32_t dial_offset_hz, float tones_span_hz) {
    const int far = tx_base_hz(audio_offset_hz, dial_offset_hz);
    if (tx_tones_in_range(far, (float)far + tones_span_hz)) return {0, far};
    return {dial_offset_hz, audio_offset_hz};
}

// FT8's slots are two of FT4's 7.5 s periods, aligned: the FT8 slot an FT4 period falls in, which an FT4
// transmission in that period deafens (deaf by overlap; an FT8 transmission deafens both its FT4 periods
// through tx_active).
inline int64_t tx_ft8_slot_of_ft4_period(int64_t ft4_period_idx) {
    return ft4_period_idx / 2;
}
