#include "decode_budget.h"

#include "decode_limits.h"

// A negative index (a clock before 1970) is still a slot: its parity is its low bit.
static int second_half(int64_t period_idx)
{
    return (int)(period_idx & 1);
}

int decode_budget_units(int ft4, int64_t period_idx, int beside_other)
{
    if (!ft4) return beside_other ? DECODE_BUDGET_FT8_BESIDE_FT4 : DECODE_BUDGET_UNITS;
    return (beside_other && second_half(period_idx)) ? DECODE_BUDGET_FT4_BESIDE_FT8 : DECODE_BUDGET_FT4;
}

int decode_trigger_blocks(int ft4, int64_t period_idx, int beside_other)
{
    if (!ft4) return DECODE_TRIGGER_FT8;
    return (beside_other && second_half(period_idx)) ? DECODE_TRIGGER_FT4_BESIDE_FT8 : DECODE_TRIGGER_FT4;
}

int decode_cost_search(int ft4)
{
    return ft4 ? DECODE_COST_SEARCH_FT4 : DECODE_COST_SEARCH;
}

int decode_plan_shared(const int* ft4, int n, int streams_differ)
{
    int of_mode[2] = {0, 0};
    for (int i = 0; i < n; ++i) ++of_mode[ft4[i] ? 1 : 0];
    return n > 1 && (streams_differ || of_mode[0] > 1 || of_mode[1] > 1);
}

// The first m channels' units a cycle, split evenly with each held to its mode's most. 1 if every period
// reaches its floor.
static int shares_for(const int* ft4, int m, int capacity_units, int* cycle_units)
{
    int capped[m > 0 ? m : 1];
    int left = capacity_units, open = m;
    for (int i = 0; i < m; ++i) {
        capped[i] = 0;
        cycle_units[i] = 0;
    }
    // A channel whose most is under the even share takes its most; the rest share what that leaves.
    for (int again = 1; again && open > 0;) {
        again = 0;
        const int share = left / open;
        for (int i = 0; i < m; ++i) {
            const int most = ft4[i] ? 2 * DECODE_BUDGET_FT4 : DECODE_BUDGET_UNITS;
            if (!capped[i] && most <= share) {
                capped[i] = 1;
                cycle_units[i] = most;
                left -= most;
                --open;
                again = 1;
            }
        }
    }
    for (int i = 0; i < m; ++i) {
        if (!capped[i]) cycle_units[i] = left / open;
    }
    for (int i = 0; i < m; ++i) {
        const int period = ft4[i] ? cycle_units[i] / 2 : cycle_units[i];
        if (period < (ft4[i] ? DECODE_SHARE_FLOOR_FT4 : DECODE_SHARE_FLOOR_FT8)) return 0;
    }
    return 1;
}

int decode_plan_shares(const int* ft4, int n, int capacity_units, int* units_out)
{
    int admitted = 0;
    for (int i = 0; i < n; ++i) units_out[i] = 0;
    int cycle_units[n > 0 ? n : 1];
    for (int m = n; m > 0; --m) {
        if (shares_for(ft4, m, capacity_units, cycle_units)) {
            admitted = m;
            break;
        }
    }
    for (int i = 0; i < admitted; ++i) {
        units_out[i] = ft4[i] ? cycle_units[i] / 2 : cycle_units[i];
    }
    return admitted;
}

int32_t decode_order_due_ms(int64_t now_ms, int32_t period_ms, int32_t trigger_ms, int32_t grace_ms)
{
    if (period_ms <= 0 || now_ms < 0) return INT32_MAX;
    int32_t due = trigger_ms - (int32_t)(now_ms % period_ms);
    if (due < -grace_ms) due += period_ms;
    return due;
}

int decode_order_pick(const int* channels, int n, int reply_channel, int32_t reply_due_ms, int32_t hold_ms)
{
    if (n <= 0) return -1;
    if (reply_channel < 0) return 0;
    for (int i = 0; i < n; ++i) {
        if (channels[i] == reply_channel) return i;
    }
    return reply_due_ms <= hold_ms ? -1 : 0;
}

int decode_order_reply_units(int share_units)
{
    return share_units > DECODE_REPLY_UNITS ? DECODE_REPLY_UNITS : share_units;
}
