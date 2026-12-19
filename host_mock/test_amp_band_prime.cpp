#include <cstdio>
#include <string>
#include <vector>

#include "amp_band_prime.h"

namespace {

int fails = 0;
std::vector<std::string> calls;
amp_band_prime_event_t last_event = {};
int event_count = 0;
bool fail_key = false;
int not_yet = 0;  // how many more key() calls find the radio still changing band

void expect(bool condition, const char* message)
{
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", message);
        ++fails;
    }
}

esp_err_t key()
{
    calls.push_back("on");
    if (not_yet > 0) {
        --not_yet;
        return ESP_ERR_NOT_FINISHED;
    }
    return fail_key ? ESP_FAIL : ESP_OK;
}

esp_err_t unkey()
{
    calls.push_back("off");
    return ESP_OK;
}

void on_event(const amp_band_prime_event_t* event, void*)
{
    last_event = *event;
    ++event_count;
}

const amp_band_prime_io_t io = {key, unkey};
const amp_band_prime_io_t no_key = {nullptr, unkey};

void reset_observation()
{
    calls.clear();
    last_event = {};
    event_count = 0;
    fail_key = false;
    not_yet = 0;
}

}  // namespace

int main()
{
    expect(amp_band_prime_request_start(nullptr, 0, on_event, nullptr) == AMP_BAND_PRIME_START_UNSUPPORTED &&
               amp_band_prime_request_start(&no_key, 0, on_event, nullptr) == AMP_BAND_PRIME_START_UNSUPPORTED,
           "a radio without a carrier is refused");
    expect(!amp_band_prime_busy(), "and nothing is left busy by the refusal");

    reset_observation();
    expect(amp_band_prime_request_start(&io, 0, on_event, nullptr) == AMP_BAND_PRIME_START_OK,
           "prime request accepted");
    expect(amp_band_prime_busy(), "accepted request is busy before its first tick");
    expect(amp_band_prime_request_start(&io, 0, on_event, nullptr) == AMP_BAND_PRIME_START_BUSY,
           "a second request is refused");
    amp_band_prime_tick(1000);
    expect(calls == std::vector<std::string>{"on"}, "first tick puts the carrier on");
    amp_band_prime_tick(1000 + AMP_BAND_PRIME_PULSE_MS - 1);
    expect(calls.size() == 1, "pulse remains keyed for its full duration");
    expect(amp_band_prime_busy() && amp_band_prime_active(), "and is busy while it is");
    amp_band_prime_tick(1000 + AMP_BAND_PRIME_PULSE_MS);
    expect(calls == std::vector<std::string>({"on", "off"}), "pulse ends with the carrier taken off");
    expect(event_count == 1 && last_event.kind == AMP_BAND_PRIME_DONE, "completion is reported");
    expect(!amp_band_prime_busy() && !amp_band_prime_active(), "completion returns to idle");
    amp_band_prime_tick(1000 + AMP_BAND_PRIME_PULSE_MS + 10);
    expect(calls.size() == 2 && event_count == 1, "and nothing more is sent to the radio");

    // A radio whose RF starts a while after the key (an HL2: its relay, an amplifier's): the pulse is that
    // much longer, so the amplifier still has the whole pulse of RF.
    reset_observation();
    expect(amp_band_prime_request_start(&io, 130, on_event, nullptr) == AMP_BAND_PRIME_START_OK,
           "request with a lead accepted");
    amp_band_prime_tick(1500);
    amp_band_prime_tick(1500 + 130 + AMP_BAND_PRIME_PULSE_MS - 1);
    expect(calls == std::vector<std::string>{"on"}, "the lead is added to the pulse");
    amp_band_prime_tick(1500 + 130 + AMP_BAND_PRIME_PULSE_MS);
    expect(calls == std::vector<std::string>({"on", "off"}) && event_count == 1 && last_event.kind == AMP_BAND_PRIME_DONE,
           "which ends that much later");
    reset_observation();
    expect(amp_band_prime_request_start(&io, -5, on_event, nullptr) == AMP_BAND_PRIME_START_OK, "a negative lead");
    amp_band_prime_tick(1800);
    amp_band_prime_tick(1800 + AMP_BAND_PRIME_PULSE_MS);
    expect(calls == std::vector<std::string>({"on", "off"}), "is taken as none");

    reset_observation();
    fail_key = true;
    expect(amp_band_prime_request_start(&io, 0, on_event, nullptr) == AMP_BAND_PRIME_START_OK,
           "failed-key request accepted");
    amp_band_prime_tick(2000);
    expect(amp_band_prime_busy() && event_count == 0, "a failed key is not over until the carrier is taken off");
    amp_band_prime_tick(2010);
    expect(calls == std::vector<std::string>({"on", "off"}), "a failed key is still followed by the carrier off");
    expect(event_count == 1 && last_event.kind == AMP_BAND_PRIME_ABORTED &&
               last_event.abort_reason == AMP_BAND_PRIME_ABORT_RADIO,
           "a carrier the radio refused aborts");
    expect(!amp_band_prime_busy(), "and returns to idle");

    reset_observation();
    expect(amp_band_prime_request_start(&io, 0, on_event, nullptr) == AMP_BAND_PRIME_START_OK,
           "stall request accepted");
    amp_band_prime_tick(3000);
    amp_band_prime_tick(4101);
    expect(calls == std::vector<std::string>({"on", "off"}), "a stalled keyed pulse is de-keyed");
    expect(event_count == 1 && last_event.kind == AMP_BAND_PRIME_ABORTED &&
               last_event.abort_reason == AMP_BAND_PRIME_ABORT_STALLED,
           "a delayed tick reports a stall");

    reset_observation();
    expect(amp_band_prime_request_start(&io, 0, on_event, nullptr) == AMP_BAND_PRIME_START_OK,
           "cancel request accepted");
    amp_band_prime_tick(5000);
    amp_band_prime_request_cancel();
    amp_band_prime_tick(5010);
    expect(calls == std::vector<std::string>({"on", "off"}), "cancel takes the carrier off");
    expect(event_count == 1 && last_event.kind == AMP_BAND_PRIME_ABORTED &&
               last_event.abort_reason == AMP_BAND_PRIME_ABORT_CANCELLED,
           "cancel is reported");

    reset_observation();
    expect(amp_band_prime_request_start(&io, 0, on_event, nullptr) == AMP_BAND_PRIME_START_OK,
           "request to cancel before its first tick accepted");
    amp_band_prime_request_cancel();
    amp_band_prime_tick(6000);
    expect(calls.empty() && event_count == 1 && last_event.kind == AMP_BAND_PRIME_ABORTED &&
               last_event.abort_reason == AMP_BAND_PRIME_ABORT_CANCELLED && !amp_band_prime_busy(),
           "one cancelled before it keyed never keys");

    // A radio still taking the band change that asked for the prime (an HL2's stream applies one at its next
    // packet, or once the last transmission's RF is down) keyed nothing: asked again, not given up on.
    reset_observation();
    not_yet = 3;
    expect(amp_band_prime_request_start(&io, 0, on_event, nullptr) == AMP_BAND_PRIME_START_OK,
           "request on a radio still changing band accepted");
    amp_band_prime_tick(7000);
    amp_band_prime_tick(7010);
    amp_band_prime_tick(7020);
    expect(calls == std::vector<std::string>({"on", "on", "on"}) && amp_band_prime_busy() && event_count == 0,
           "a radio still changing band is asked again, with nothing to take off");
    amp_band_prime_tick(7030);
    amp_band_prime_tick(7030 + AMP_BAND_PRIME_PULSE_MS - 1);
    expect(calls.size() == 4 && event_count == 0, "the pulse is timed from the key that took");
    amp_band_prime_tick(7030 + AMP_BAND_PRIME_PULSE_MS);
    expect(calls == std::vector<std::string>({"on", "on", "on", "on", "off"}) && event_count == 1 &&
               last_event.kind == AMP_BAND_PRIME_DONE,
           "and ends as any other");

    reset_observation();
    not_yet = 1000;
    expect(amp_band_prime_request_start(&io, 0, on_event, nullptr) == AMP_BAND_PRIME_START_OK,
           "request on a radio that never takes the band accepted");
    amp_band_prime_tick(9000);
    amp_band_prime_tick(9999);
    expect(calls.size() == 2 && event_count == 0, "it is asked for a second");
    amp_band_prime_tick(10000);
    amp_band_prime_tick(10010);
    expect(calls == std::vector<std::string>({"on", "on", "on", "off"}) && event_count == 1 &&
               last_event.kind == AMP_BAND_PRIME_ABORTED && last_event.abort_reason == AMP_BAND_PRIME_ABORT_RADIO &&
               !amp_band_prime_busy(),
           "and then given up on, as a carrier the radio refused");

    reset_observation();
    not_yet = 1000;
    expect(amp_band_prime_request_start(&io, 0, on_event, nullptr) == AMP_BAND_PRIME_START_OK,
           "request to cancel while the radio changes band accepted");
    amp_band_prime_tick(11000);
    amp_band_prime_request_cancel();
    amp_band_prime_tick(11010);
    expect(calls == std::vector<std::string>{"on"} && event_count == 1 && last_event.kind == AMP_BAND_PRIME_ABORTED &&
               last_event.abort_reason == AMP_BAND_PRIME_ABORT_CANCELLED && !amp_band_prime_busy(),
           "one cancelled while it waits never keyed, so has nothing to take off");

    // Before a transmission: prime a band the amplifier is not on, once.
    expect(amp_band_prime_needed(1, AMP_BAND_PRIME_NONE, 3), "boot or after a sweep: the first transmission primes");
    expect(amp_band_prime_needed(1, 5, 3), "the last RF on another band: this transmission primes");
    expect(!amp_band_prime_needed(1, 3, 3), "the last RF on this band: no prime");
    expect(!amp_band_prime_needed(0, AMP_BAND_PRIME_NONE, 3), "priming off: never");
    expect(!amp_band_prime_needed(1, AMP_BAND_PRIME_NONE, -1), "no band selected: never");

    // Ahead of a transmission: only in the slot's quiet end, and over before the next slot.
    expect(!amp_band_prime_quiet(0, 120), "a slot's start: stations are transmitting");
    expect(!amp_band_prime_quiet(13140, 120), "the last tone at DT 0 just ended: one at DT +0.5 has not");
    expect(!amp_band_prime_quiet(AMP_BAND_PRIME_QUIET_FROM_MS - 1, 120), "just before the quiet end");
    expect(amp_band_prime_quiet(AMP_BAND_PRIME_QUIET_FROM_MS, 120), "the quiet end begins");
    expect(amp_band_prime_quiet(15000 - 120 - AMP_BAND_PRIME_PULSE_MS - AMP_BAND_PRIME_QUIET_MARGIN_MS, 120),
           "the last start whose pulse is off before the boundary");
    expect(!amp_band_prime_quiet(15000 - 120 - AMP_BAND_PRIME_PULSE_MS - AMP_BAND_PRIME_QUIET_MARGIN_MS + 1, 120),
           "a millisecond later would run into the next slot");
    expect(!amp_band_prime_quiet(AMP_BAND_PRIME_QUIET_FROM_MS, 800),
           "a lead too long for the quiet end: never ahead, only before the transmission");
    expect(amp_band_prime_quiet(AMP_BAND_PRIME_QUIET_FROM_MS, -5), "a negative lead counts as none");

    if (fails) {
        fprintf(stderr, "%d amp band-prime test(s) failed\n", fails);
        return 1;
    }
    printf("amp band-prime tests passed\n");
    return 0;
}
