// The slot our transmission covers is skipped on the channel that would hear it, in that channel's own units,
// and a skipped slot marks the applied index the TX gate reads (ft8_tx_slot.h).
#include <cstdio>
#include <cstdint>

#include "decode_tx_state.h"
#include "ft8_tx_slot.h"
#include "tx_timing.h"

static int g_fails = 0;

static void expect(bool ok, const char* msg)
{
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

static void reset()
{
    decode_tx_state_reset_channels();
}

// What tx_scheduler.cpp records when a transmission starts in slot_idx of a mode's slots, on a run of n
// channels with these slot lengths.
static void transmit(bool ft4, int64_t slot_idx, const int* period_ms, int n)
{
    const int tx_period_ms = ft4 ? 7500 : 15000;
    ft8_tx_slot_transmit(slot_idx * tx_period_ms, tx_period_ms, period_ms, n);
}

int main()
{
    // FT4 alone: the one channel is FT4, counted in 7.5 s periods. The 2026-11-22 bench run decoded our own CQ
    // here, the period compared with the FT8 slot it falls in.
    reset();
    const int ft4_alone[] = {7500};
    const int64_t p = 239380402;
    transmit(true, p, ft4_alone, 1);
    expect(!ft8_tx_slot_is_tx(0, p - 1), "FT4 alone: the period before ours decodes");
    expect(ft8_tx_slot_is_tx(0, p), "FT4 alone: the period we transmitted in is skipped");
    expect(!ft8_tx_slot_is_tx(0, tx_ft8_slot_of_ft4_period(p)), "FT4 alone: a period numbered as the FT8 slot is not ours");
    ft8_tx_slot_mark_applied(0, p);
    ft8_tx_slot_clear(0, p);
    expect(decode_tx_state_get_applied_idx(0) == p, "FT4 alone: the skip marks the channel's gate applied");
    expect(decode_tx_state_get_tx_deaf_idx(0) == -1, "FT4 alone: the skip clears the period");
    expect(!ft8_tx_slot_is_tx(0, p), "FT4 alone: once cleared, the period is not skipped again");

    // FT8 with FT4 beside it, an FT8 transmission: its slot on FT8's channel. FT4's channel is told nothing: each
    // of its periods the transmission covers is still under it at its trigger, which tx_active skips, and one
    // cancelled early leaves FT4's periods to decode.
    reset();
    const int beside[] = {15000, 7500};
    const int64_t s = 119690201;
    transmit(false, s, beside, 2);
    expect(ft8_tx_slot_is_tx(0, s), "FT8: the slot we transmitted in is skipped");
    expect(!ft8_tx_slot_is_tx(0, s + 1), "FT8: the next slot decodes");
    expect(!ft8_tx_slot_is_tx(1, 2 * s) && !ft8_tx_slot_is_tx(1, 2 * s + 1), "FT8: FT4's periods are tx_active's to skip");
    ft8_tx_slot_mark_applied(0, s);
    ft8_tx_slot_clear(0, s);
    expect(decode_tx_state_get_applied_idx(0) == s, "FT8: the skip marks FT8's gate applied");
    expect(decode_tx_state_get_applied_idx(1) == -1, "FT8: FT8's slot leaves FT4's gate alone");
    expect(decode_tx_state_get_tx_deaf_idx(0) == -1, "FT8: the skip clears the slot");
    expect(decode_tx_state_get_tx_deaf_idx(1) == -1, "FT8: and FT4's channel was told no period");

    // FT4 beside FT8, an FT4 transmission: its period on FT4's channel and its FT8 slot on FT8's; the other FT4
    // period in that slot still decodes.
    reset();
    const int64_t q = 239380404;
    transmit(true, q, beside, 2);
    expect(ft8_tx_slot_is_tx(1, q), "beside: the FT4 period we transmitted in is skipped");
    expect(!ft8_tx_slot_is_tx(1, q + 1), "beside: the other FT4 period in the slot decodes");
    expect(ft8_tx_slot_is_tx(0, tx_ft8_slot_of_ft4_period(q)), "beside: the FT8 slot it falls in is skipped");
    ft8_tx_slot_mark_applied(1, q);
    expect(decode_tx_state_get_applied_idx(1) == q, "beside: the FT4 skip marks FT4's gate");
    expect(decode_tx_state_get_applied_idx(0) == -1, "beside: the FT4 channel leaves FT8's mark");
    ft8_tx_slot_clear(1, q);
    expect(decode_tx_state_get_tx_deaf_idx(1) == -1, "beside: the FT4 skip clears its period");
    expect(decode_tx_state_get_tx_deaf_idx(0) == tx_ft8_slot_of_ft4_period(q), "beside: and leaves FT8's slot");

    // A mark never goes back.
    ft8_tx_slot_mark_applied(1, q - 3);
    expect(decode_tx_state_get_applied_idx(1) == q, "an older period does not lower the mark");

    // Two channels of one mode, on two bands, with FT4 on each: a transmission deafens each in its own slot, and
    // each channel skips, clears and marks for itself, so one band's skip neither clears the other's index nor
    // opens the other's gate.
    reset();
    const int two_bands[] = {15000, 7500, 15000, 7500};
    transmit(false, s, two_bands, 4);
    expect(ft8_tx_slot_is_tx(0, s) && ft8_tx_slot_is_tx(2, s), "two bands: both FT8 channels are deaf in the slot");
    expect(!ft8_tx_slot_is_tx(1, 2 * s) && !ft8_tx_slot_is_tx(3, 2 * s), "two bands: neither FT4 channel is told a period");
    reset();
    transmit(true, q, two_bands, 4);
    expect(ft8_tx_slot_is_tx(1, q) && ft8_tx_slot_is_tx(3, q), "two bands: an FT4 transmission's period on both FT4 channels");
    expect(ft8_tx_slot_is_tx(0, q / 2) && ft8_tx_slot_is_tx(2, q / 2), "two bands: and its FT8 slot on both FT8 channels");
    reset();
    transmit(false, s, two_bands, 4);
    ft8_tx_slot_mark_applied(2, s);
    ft8_tx_slot_clear(2, s);
    expect(ft8_tx_slot_is_tx(0, s), "two bands: one FT8 channel's skip leaves the other's index");
    expect(decode_tx_state_get_applied_idx(0) == -1, "two bands: and does not open the other's gate");
    expect(decode_tx_state_get_applied_idx(2) == s, "two bands: it marks its own");

    // A new run's channels are other channels: every mark starts again.
    reset();
    expect(decode_tx_state_get_applied_idx(2) == -1 && decode_tx_state_get_tx_deaf_idx(0) == -1, "a reset clears every mark");
    // A channel the build does not hold has no marks and is never ours.
    decode_tx_state_set_applied_idx(DECODE_TX_CHANNELS, 5);
    expect(decode_tx_state_get_applied_idx(DECODE_TX_CHANNELS) == -1 && decode_tx_state_get_applied_idx(-1) == -1,
           "no such channel: no mark");
    expect(!ft8_tx_slot_is_tx(-1, -1), "no such channel: never our slot");

    if (g_fails) return 1;
    printf("test_tx_slot: all passed\n");
    return 0;
}
