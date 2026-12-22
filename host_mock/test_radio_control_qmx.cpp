// The QMX's own backend (components/radio_control/radio_control_qmx.cpp) under the dispatcher every caller uses, against
// a radio that takes CAT as the bench found a QMX to (docs/architecture/radio.md, QMX SWR Tune over CAT): MD8; keys
// a carrier on the dial it finds, and FA is refused, silently to us, while the radio is keyed or in SWR Tune. So a stop
// that sends the receive dial back too early leaves the fake on the wrong dial, as it would the radio.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "dial_history.h"
#include "radio_control.h"
#include "radio_transport.h"
#include "rtc_core.h"

static int g_fails = 0;

static void expect(bool ok, const char* msg)
{
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

struct FakeQmx {
    int dial_hz = 0;
    int mode = 6;
    bool keyed = false;
    int carrier_hz = 0;  // the dial SWR Tune last keyed on
    int refused = 0;
    std::string sent;
    int fail_at = 0;  // the send to fail, counted from 1; 0 none
    int sends = 0;
};
static FakeQmx g_radio;

static void take(const std::string& cmd)
{
    if (cmd.rfind("FA", 0) == 0 && cmd.size() > 2) {
        if (g_radio.keyed || g_radio.mode == 8) {
            ++g_radio.refused;
        } else {
            g_radio.dial_hz = atoi(cmd.c_str() + 2);
        }
    } else if (cmd == "MD8") {
        g_radio.mode = 8;
        g_radio.keyed = true;
        g_radio.carrier_hz = g_radio.dial_hz;
    } else if (cmd == "MD6") {
        g_radio.mode = 6;
    } else if (cmd == "TX") {
        g_radio.keyed = true;
    } else if (cmd == "RX") {
        g_radio.keyed = false;
    }
}

bool cat_cdc_ready(void) { return true; }
esp_err_t cat_cdc_send(const uint8_t* data, size_t len, uint32_t)
{
    if (++g_radio.sends == g_radio.fail_at) return ESP_FAIL;
    const std::string line(reinterpret_cast<const char*>(data), len);
    g_radio.sent += line;
    for (size_t from = 0, to; (to = line.find(';', from)) != std::string::npos; from = to + 1) {
        take(line.substr(from, to - from));
    }
    return ESP_OK;
}
void cat_cdc_reset_parsed_meters(void) {}
bool cat_cdc_get_parsed_meters(int*, int*) { return false; }
bool cat_cdc_get_parsed_freq(int*) { return false; }
bool cat_cdc_get_parsed_sr(int*) { return false; }
bool cat_cdc_get_parsed_q9(int*) { return false; }
void cat_cdc_reset_parsed_q9(void) {}
void cat_cdc_reset_parsed_if(void) {}
bool cat_cdc_get_version(char*, size_t) { return false; }
bool cat_cdc_get_identity(char*, size_t) { return false; }
uint32_t cat_cdc_get_mm(char*, size_t) { return 0; }
uint32_t cat_cdc_refusals(void) { return 0; }
uint32_t cat_cdc_if_changes(void) { return 0; }
bool cat_cdc_get_parsed_if(int*, int*, int*, int*) { return false; }

void dial_history_note(int64_t, uint32_t) {}
int64_t rtc_now_ms() { return 0; }
int64_t mock_clock_get() { return 0; }

static constexpr int kRx = 14084000;    // a dial placed for 14.074 and 14.090, on neither
static constexpr int kLow = 14074000;
static constexpr int kHigh = 14090000;

static void on_receive()
{
    g_radio = FakeQmx{};
    g_radio.dial_hz = kRx;
}

// In receive, in digital mode, on the receive dial, with nothing the radio refused.
static bool back()
{
    return !g_radio.keyed && g_radio.mode == 6 && g_radio.dial_hz == kRx && g_radio.refused == 0 &&
           radio_control_tx_retuned_hz() == 0 && radio_control_keyed(nullptr) == RADIO_KEYED_NONE;
}

int main()
{
    radio_control_set_backend(RADIO_CONTROL_QMX);

    for (const int channel : {kLow, kHigh}) {
        on_receive();
        expect(radio_control_set_tune(true, channel, 1500, kRx) == ESP_OK && g_radio.keyed && g_radio.carrier_hz == channel,
               "Tune's carrier is on its channel's dial, not the radio's");
        expect(radio_control_set_tune(false, 0, 0, 0) == ESP_OK && back(), "and off, the radio is back on its receive dial");

        on_receive();
        expect(radio_control_set_prime(true, channel, 1500, kRx) == ESP_OK && g_radio.carrier_hz == channel,
               "so is the amplifier prime's");
        expect(radio_control_set_tune(false, 0, 0, 0) == ESP_OK && back(), "and back after it");

        // The one stop control and the TX watchdog end what is keyed as a transmission, Tune or not.
        on_receive();
        radio_control_set_tune(true, channel, 1500, kRx);
        expect(radio_control_end_tx() == ESP_OK && back(), "a Tune ended as a transmission is comes back too");
        radio_control_set_tune(false, 0, 0, 0);
        expect(back(), "and stays there when Tune is then taken off");
    }

    // Each command of the start failing in turn: the caller takes off a carrier that did not start.
    for (int n = 1; n <= 5; ++n) {
        on_receive();
        g_radio.fail_at = n;
        expect(radio_control_set_tune(true, kLow, 1500, kRx) != ESP_OK, "a command the link lost fails the Tune");
        radio_control_set_tune(false, 0, 0, 0);
        expect(back(), "and taken off, the radio is on its receive dial whichever it was");
    }

    // A stop that loses RX; still sends the rest, and reports it.
    on_receive();
    radio_control_set_tune(true, kLow, 1500, kRx);
    g_radio.fail_at = g_radio.sends + 1;
    expect(radio_control_set_tune(false, 0, 0, 0) != ESP_OK, "a stop that lost RX; says so");

    // On the receive dial the radio gets what it always has.
    on_receive();
    radio_control_set_tune(true, kRx, 1500, kRx);
    radio_control_set_tune(false, 0, 0, 0);
    expect(g_radio.sent == "MD6;FR0;FT0;FA00014084000;MD8;RX;MD6;" && back(), "Tune on the receive dial sends no retune back");

    // A transmission after a Tune is untouched by it.
    on_receive();
    radio_control_begin_tx(kLow, 1500, kRx);
    expect(g_radio.keyed && g_radio.dial_hz == kLow, "a message below the receive dial retunes");
    radio_control_end_tx();
    expect(back() && g_radio.sent == "MD6;FA00014074000;TX;RX;FA00014084000;", "and returns, with no mode sent that a message does not need");

    if (g_fails) {
        fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    printf("test_radio_control_qmx: ok\n");
    return 0;
}
