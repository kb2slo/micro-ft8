// decode_budget.h: where a slot's decode starts and what it may spend, by mode and by what shares its window.
#include <cstdio>

extern "C" {
#include "decode_budget.h"
#include "decode_limits.h"
}

static int g_fails = 0;

static void expect_int(long long got, long long want, const char* msg)
{
    if (got != want) {
        fprintf(stderr, "FAIL: %s (got %lld want %lld)\n", msg, got, want);
        ++g_fails;
    }
}

static void expect(bool ok, const char* msg)
{
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

int main()
{
    // FT8: its start whatever is beside it, and its budget smaller beside FT4.
    expect_int(decode_trigger_blocks(0, 119604723, 0), DECODE_TRIGGER_FT8, "FT8 alone starts at its blocks");
    expect_int(decode_trigger_blocks(0, 119604723, 1), DECODE_TRIGGER_FT8, "and beside FT4");
    expect_int(decode_budget_units(0, 119604723, 0), DECODE_BUDGET_UNITS, "FT8 alone");
    expect_int(decode_budget_units(0, 119604723, 1), DECODE_BUDGET_FT8_BESIDE_FT4, "FT8 beside FT4");
    // FT4: alone, or a first period beside FT8, starts late with its own budget; a second period beside FT8
    // starts early with a small one.
    expect_int(decode_trigger_blocks(1, 239209447, 0), DECODE_TRIGGER_FT4, "FT4 alone, any period");
    expect_int(decode_budget_units(1, 239209447, 0), DECODE_BUDGET_FT4, "FT4 alone, any period");
    expect_int(decode_trigger_blocks(1, 239209446, 1), DECODE_TRIGGER_FT4, "FT4 first period beside FT8");
    expect_int(decode_budget_units(1, 239209446, 1), DECODE_BUDGET_FT4, "FT4 first period beside FT8");
    expect_int(decode_trigger_blocks(1, 239209447, 1), DECODE_TRIGGER_FT4_BESIDE_FT8, "FT4 second period beside FT8");
    expect_int(decode_budget_units(1, 239209447, 1), DECODE_BUDGET_FT4_BESIDE_FT8, "FT4 second period beside FT8");
    expect_int(decode_budget_units(1, -1, 1), DECODE_BUDGET_FT4_BESIDE_FT8, "a negative index keeps its parity");
    // An FT4 period index 2k and 2k+1 lie in FT8 slot k: the second half starts at the FT8 slot's middle.
    expect_int((239209447LL * 7500) / 15000, 119604723, "FT4 period 2k+1 is in FT8 slot k");
    // The timing the design rests on, at the rates two workers run on the air with the hand-off (decode_limits.h:
    // 0.221 ms a unit alone, 0.243 beside FT4): every start leaves its deadline, and FT4's second period is
    // done before FT8 starts, so they never share the cores.
    const double ft8_start_ms = DECODE_TRIGGER_FT8 * 160.0;
    const double ft4_second_start_ms = 7500.0 + DECODE_TRIGGER_FT4_BESIDE_FT8 * 48.0;
    const double ft4_first_start_ms = DECODE_TRIGGER_FT4 * 48.0;
    expect(ft8_start_ms + 14 + DECODE_BUDGET_UNITS * 0.221 < 15000.0, "FT8 alone ends before its boundary");
    expect(ft8_start_ms + 14 + DECODE_BUDGET_FT8_BESIDE_FT4 * 0.243 < 15000.0, "FT8 beside FT4 ends before it");
    expect(ft4_first_start_ms + 14 + DECODE_BUDGET_FT4 * 0.243 < 7500.0, "FT4's first period ends before its own");
    expect(ft4_second_start_ms + 14 + DECODE_BUDGET_FT4_BESIDE_FT8 * 0.243 < ft8_start_ms,
           "FT4's second period ends before FT8 starts");
    // Each start fits its waterfall: FT8 93 blocks a slot, FT4 156 a period.
    expect(DECODE_TRIGGER_FT8 < 93 && DECODE_TRIGGER_FT4 < 156, "starts fit the waterfalls");
    expect_int(decode_cost_search(0), DECODE_COST_SEARCH, "FT8's search");
    expect_int(decode_cost_search(1), DECODE_COST_SEARCH_FT4, "FT4's search");
    // Who shares: two of a mode end their slots together, on one stream or two; FT8 with FT4 beside it does not.
    {
        const int ft8_ft4[] = {0, 1}, two_ft8[] = {0, 0}, two_ft8_ft4[] = {0, 0, 1}, ft4_two[] = {0, 1, 1};
        expect_int(decode_plan_shared(ft8_ft4, 1, 0), 0, "one channel has its own budget");
        expect_int(decode_plan_shared(ft8_ft4, 2, 0), 0, "FT8 with FT4 on one stream keep theirs");
        expect_int(decode_plan_shared(ft8_ft4, 2, 1), 1, "on two streams they share");
        expect_int(decode_plan_shared(two_ft8, 2, 0), 1, "two FT8 on one stream share");
        expect_int(decode_plan_shared(two_ft8_ft4, 3, 0), 1, "with FT4 too");
        expect_int(decode_plan_shared(ft4_two, 3, 0), 1, "and two FT4 beside FT8");
    }
    // A shared budget: channels split a cycle's units evenly, each held to its mode's most.
    {
        int units[6];
        const int four[] = {0, 1, 0, 1};  // FT8 and FT4 on each of two bands
        expect_int(decode_plan_shares(four, 4, DECODE_SHARED_UNITS, units), 4, "two bands, FT8 and FT4 on each: all four admitted");
        expect(units[0] == DECODE_SHARED_UNITS / 4 && units[2] == units[0], "each FT8 channel gets a quarter of the cycle");
        expect(units[1] == DECODE_SHARED_UNITS / 8 && units[3] == units[1], "each FT4 channel the same, over its two periods");
        expect(units[0] + 2 * units[1] + units[2] + 2 * units[3] <= DECODE_SHARED_UNITS, "and together no more than the cycle holds");
        const int two[] = {0, 0};  // two FT8 bands
        expect_int(decode_plan_shares(two, 2, DECODE_SHARED_UNITS, units), 2, "two FT8 bands: both admitted");
        expect(units[0] == DECODE_BUDGET_UNITS && units[1] == DECODE_BUDGET_UNITS, "each at FT8's budget alone: never more");
        const int three[] = {0, 1, 0};
        expect_int(decode_plan_shares(three, 3, DECODE_SHARED_UNITS, units), 3, "three channels: all admitted");
        expect(units[0] == DECODE_BUDGET_UNITS && units[2] == DECODE_BUDGET_UNITS &&
                   units[1] == (DECODE_SHARED_UNITS - 2 * DECODE_BUDGET_UNITS) / 2,
               "what FT8's most leaves of its even share goes to FT4");
        const int order_a[] = {0, 0, 1, 1}, order_b[] = {1, 0, 1, 0};
        int a[4], b[4];
        decode_plan_shares(order_a, 4, DECODE_SHARED_UNITS, a);
        decode_plan_shares(order_b, 4, DECODE_SHARED_UNITS, b);
        expect(a[0] == b[1] && a[2] == b[0], "no channel is ranked: a share does not depend on the plan's order");
        // Admission: channels are refused from the plan's end while any share would fall under its floor.
        expect_int(decode_plan_shares(four, 4, 4 * DECODE_SHARE_FLOOR_FT8, units), 4, "at the floor: admitted");
        expect_int(decode_plan_shares(four, 4, 4 * DECODE_SHARE_FLOOR_FT8 - 4, units), 3, "just under: the last channel is refused");
        expect(units[3] == 0 && units[0] >= DECODE_SHARE_FLOOR_FT8, "a refused channel gets nothing, and the rest are over the floor");
        expect_int(decode_plan_shares(four, 4, DECODE_SHARE_FLOOR_FT8, units), 1, "a cycle that holds one channel admits one");
        expect_int(decode_plan_shares(four, 4, DECODE_SHARE_FLOOR_FT8 - 1, units), 0, "and one that holds none admits none");
        const int six[] = {0, 0, 0, 0, 0, 0};
        expect_int(decode_plan_shares(six, 6, DECODE_SHARED_UNITS, units), 6, "six FT8 channels at 3,666 each are admitted");
        expect_int(decode_plan_shares(six, 6, 8000, units), 5, "at 8,000 a cycle only five are");
        int again[6];
        decode_plan_shares(six, 6, 8000, again);
        expect(again[0] == units[0] && again[4] == units[4] && again[5] == 0, "the same plan gets the same shares every time");
        expect_int(decode_plan_shares(four, 0, DECODE_SHARED_UNITS, units), 0, "no channels, none admitted");
    }
    {
        // The order: FT8's trigger is 13,280 ms into 15 s, FT4's 5,760 ms into 7.5 s.
        expect_int(decode_order_due_ms(12000, 15000, 13280, 300), 1280, "1.28 s before the trigger");
        expect_int(decode_order_due_ms(15000 * 7 + 13280, 15000, 13280, 300), 0, "at it, in any slot");
        expect_int(decode_order_due_ms(13500, 15000, 13280, 300), -220, "just past it, still this slot's");
        expect_int(decode_order_due_ms(13581, 15000, 13280, 300), 14699, "past the grace, the next slot's");
        expect_int(decode_order_due_ms(200, 15000, 13280, 300), 13080, "early in a slot");
        expect_int(decode_order_due_ms(7500 + 5700, 7500, 5760, 300), 60, "an FT4 period's, in the slot's second half");
        const int waiting[] = {1, 3, 0, 2};
        expect_int(decode_order_pick(waiting, 0, 0, 0, 1000), -1, "nothing waiting: wait");
        expect_int(decode_order_pick(waiting, 4, -1, 0, 1000), 0, "no reply waited on: as they came");
        expect_int(decode_order_pick(waiting, 4, 0, 0, 1000), 2, "the reply's channel first, whatever came before it");
        expect_int(decode_order_pick(waiting, 2, 0, 20, 1000), -1, "its slot due in 20 ms: the others wait");
        expect_int(decode_order_pick(waiting, 2, 0, -250, 1000), -1, "and through the grace after its trigger");
        expect_int(decode_order_pick(waiting, 2, 0, 1000, 1000), -1, "held at the limit");
        expect_int(decode_order_pick(waiting, 2, 0, 1001, 1000), 0, "not due soon: the others go, as they came");
        expect_int(decode_order_pick(waiting, 2, 0, 14699, 1000), 0, "its slot never came (we transmitted in it): released after the grace");
        expect_int(decode_order_pick(waiting, 2, 5, 14699, 1000), 0, "a channel the run does not hold delays nothing once past");
        expect_int(decode_order_reply_units(5500), DECODE_REPLY_UNITS, "the reply's channel spends no more than fits before the boundary");
        expect_int(decode_order_reply_units(2750), 2750, "a share under that is kept");
        expect_int(decode_order_reply_units(0), 0, "and one band's own budget is not a share");
        const int twice[] = {2, 0, 1, 0};
        expect_int(decode_order_pick(twice, 4, 0, 0, 1000), 1, "two of the reply's channel: the older");
        // FT4 comes due 20 ms before FT8 on the same receiver: with a reply waited on in FT8 it is held, not started.
        const int32_t ft8_due = decode_order_due_ms(13260, 15000, 13280, 300);
        const int ft4_first[] = {1};
        expect_int(decode_order_pick(ft4_first, 1, 0, ft8_due, 1000), -1, "FT4 at 13.26 s waits for FT8's slot at 13.28 s");
    }
    if (g_fails == 0) printf("decode_budget: all checks passed\n");
    return g_fails ? 1 : 0;
}
