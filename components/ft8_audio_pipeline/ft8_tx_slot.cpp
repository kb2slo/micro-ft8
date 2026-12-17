#include "ft8_tx_slot.h"

#include "decode_tx_state.h"

void ft8_tx_slot_transmit(int64_t tx_slot_start_ms, int tx_period_ms, const int* period_ms, int n)
{
    for (int c = 0; c < n; ++c) {
        if (period_ms[c] > 0 && period_ms[c] >= tx_period_ms) {
            decode_tx_state_set_tx_deaf_idx(c, tx_slot_start_ms / period_ms[c]);
        }
    }
}

bool ft8_tx_slot_is_tx(int channel, int64_t slot_idx)
{
    return slot_idx >= 0 && slot_idx == decode_tx_state_get_tx_deaf_idx(channel);
}

void ft8_tx_slot_clear(int channel, int64_t slot_idx)
{
    if (ft8_tx_slot_is_tx(channel, slot_idx)) decode_tx_state_set_tx_deaf_idx(channel, -1);
}

void ft8_tx_slot_mark_applied(int channel, int64_t slot_idx)
{
    if (slot_idx > decode_tx_state_get_applied_idx(channel)) decode_tx_state_set_applied_idx(channel, slot_idx);
}
