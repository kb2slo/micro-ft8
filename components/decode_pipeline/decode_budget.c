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
