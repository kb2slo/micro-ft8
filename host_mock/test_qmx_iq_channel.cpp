// qmx_iq_channel.h: an FT4 channel beside FT8 in the QMX's I/Q window, band by band, and where the radio's dial goes to
// hold a list of channels.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

#include "qmx_iq_channel.h"

static int g_fails = 0;

static void expect(bool ok, const char* msg)
{
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

// FT4's dial minus FT8's, in Hz, from webapp/app/bands.js and kFt4DefaultKhz.
static int32_t offset(double ft4_khz, double ft8_khz)
{
    return (int32_t)((ft4_khz - ft8_khz) * 1000.0 + (ft4_khz >= ft8_khz ? 0.5 : -0.5));
}

int main()
{
    expect(qmx_iq_channel_center_hz(0) == 13500.0, "FT8 is 13,500 Hz above the LO");
    expect(qmx_iq_channel_center_hz(offset(14080, 14074)) == 19500.0, "20 m FT4 is 19,500 Hz above it");
    expect(qmx_iq_channel_center_hz(offset(7047.5, 7074)) == -13000.0, "40 m FT4 is 13,000 Hz below it");
    // Fits: 160, 80, 60, 40, 30, 20, 17, 12, 6 and 2 m.
    const double fits[][2] = {{1843, 1840}, {3575, 3573}, {5357, 5357}, {7047.5, 7074}, {10140, 10136},
                              {14080, 14074}, {18104, 18100}, {24919, 24915}, {50318, 50313}, {144170, 144174}};
    for (const auto& b : fits) {
        char msg[80];
        snprintf(msg, sizeof msg, "FT4 at %.1f kHz beside FT8 at %.0f fits", b[0], b[1]);
        expect(qmx_iq_channel_fits(offset(b[0], b[1])), msg);
    }
    // 15 and 10 m: FT4 is 66 and 106 kHz from FT8, outside the 48 kHz window.
    expect(!qmx_iq_channel_fits(offset(21140, 21074)), "15 m FT4 is refused");
    expect(!qmx_iq_channel_fits(offset(28180, 28074)), "10 m FT4 is refused");
    // The edges: audio to 21.0 kHz either side, and never over the LO.
    expect(qmx_iq_channel_fits(6000), "19,500 + 1,500 reaches the edge exactly");
    expect(!qmx_iq_channel_fits(6001), "a hertz past it does not");
    expect(qmx_iq_channel_fits(-33000), "audio down to -21,000 at the bottom edge fits");
    expect(!qmx_iq_channel_fits(-33001), "a hertz below does not");
    expect(!qmx_iq_channel_fits(-13500), "a channel centred on the LO is refused");
    expect(qmx_iq_channel_fits(-12000), "one that ends at the LO fits");
    // Placing a plan (rx_placement.h): one stream, the LO 12 kHz below the radio's dial.
    {
        RxPlacement p;
        const RxChannel ft8{14074000, RxMode::FT8}, ft4{14080000, RxMode::FT4};
        qmx_rx_place(&ft8, 1, &p);
        expect(p.refusal == nullptr && p.n == 1 && p.radio_dial_hz == 14074000, "FT8 alone is placed, the dial its own");
        expect(p.placed[0].stream == 0 && p.placed[0].stream_hz == 14062000 && p.placed[0].center_hz == 13500,
               "at 13,500 Hz above an LO 12 kHz under the dial");
        qmx_rx_place(&ft4, 1, &p);
        expect(p.refusal == nullptr && p.n == 1 && p.radio_dial_hz == 14080000 && p.placed[0].center_hz == 13500,
               "FT4 alone is placed at the dial's own place, the dial FT4's");
        const RxChannel both[] = {ft8, ft4};
        qmx_rx_place(both, 2, &p);
        expect(p.refusal == nullptr && p.n == 2 && p.radio_dial_hz == 14074000, "both on 20 m are placed, the dial FT8's");
        expect(p.placed[0].center_hz == 13500 && p.placed[1].center_hz == 19500 && p.placed[1].stream == 0 &&
                   p.placed[1].stream_hz == 14062000,
               "FT4 at 19,500 Hz on the same stream");
        const RxChannel forty[] = {{7074000, RxMode::FT8}, {7047500, RxMode::FT4}};
        qmx_rx_place(forty, 2, &p);
        expect(p.refusal == nullptr && p.placed[1].center_hz == -13000, "40 m's FT4 is placed 13,000 Hz below the LO");
        for (int c = 0; c < p.n; ++c) {
            expect((int64_t)p.placed[c].stream_hz + p.placed[c].center_hz == (int64_t)forty[c].dial_hz + 1500,
                   "a stream's place plus the centre is the channel's dial plus 1,500 Hz");
        }
        const RxChannel fifteen[] = {{21074000, RxMode::FT8}, {21140000, RxMode::FT4}};
        qmx_rx_place(fifteen, 2, &p);
        expect(p.refusal != nullptr && p.refused == 1 && p.n == 0 &&
                   strcmp(p.refusal, "a QMX hears channels up to 39 kHz apart") == 0,
               "15 m's pair is refused at FT4's channel, saying what a QMX hears");
        const RxChannel ten[] = {{28074000, RxMode::FT8}, {28180000, RxMode::FT4}};
        qmx_rx_place(ten, 2, &p);
        expect(p.refusal != nullptr && p.refused == 1 &&
                   strcmp(p.refusal, "a QMX hears channels up to 39 kHz apart") == 0,
               "10 m's pair the same");
        qmx_rx_place(&fifteen[1], 1, &p);
        expect(p.refusal == nullptr && p.n == 1, "15 m's FT4 alone is placed");
        qmx_rx_place(both, 0, &p);
        expect(p.refusal != nullptr, "an empty plan is refused");
        qmx_rx_place(both, RX_MAX_CHANNELS + 1, &p);
        expect(p.refusal != nullptr, "and one longer than the build holds");
    }
    // Where the dial goes, whatever the list's order, and every channel's centre from it.
    {
        const struct {
            const char* what;
            std::vector<RxChannel> list;
            uint32_t dial;  // 0: refused
        } dials[] = {
            {"14.074 and 14.090", {{14074000, RxMode::FT8}, {14090000, RxMode::FT8}}, 14084000},
            {"with FT4 between", {{14074000, RxMode::FT8}, {14090000, RxMode::FT8}, {14080000, RxMode::FT4}}, 14084000},
            {"7.074 and 7.056", {{7056000, RxMode::FT8}, {7074000, RxMode::FT8}}, 7074000},
            {"with 40 m's FT4", {{7056000, RxMode::FT8}, {7074000, RxMode::FT8}, {7047500, RxMode::FT4}}, 7074000},
            {"21.074 and 21.091", {{21074000, RxMode::FT8}, {21091000, RxMode::FT8}}, 21085000},
            {"no standard dial: the lowest FT8's", {{14076000, RxMode::FT8}, {14071000, RxMode::FT8}, {14068000, RxMode::FT4}}, 14071000},
            {"FT4 alone, two of them: the lowest's", {{14083000, RxMode::FT4}, {14080000, RxMode::FT4}}, 14080000},
            {"a channel over the LO moves the dial off it", {{14074000, RxMode::FT8}, {14061000, RxMode::FT8}}, 14073000},
            {"the widest pair", {{14035000, RxMode::FT8}, {14074000, RxMode::FT8}}, 14068000},
            {"a tenth of a kHz wider", {{14034900, RxMode::FT8}, {14074000, RxMode::FT8}}, 0},
            {"the widest, with one the LO then covers", {{14035000, RxMode::FT8}, {14054000, RxMode::FT4}, {14074000, RxMode::FT8}}, 0},
            {"two bands", {{14074000, RxMode::FT8}, {7074000, RxMode::FT8}}, 0},
        };
        for (const auto& t : dials) {
            std::vector<int> order(t.list.size());
            for (size_t i = 0; i < order.size(); ++i) order[i] = (int)i;
            do {
                std::vector<RxChannel> list;
                for (const int i : order) list.push_back(t.list[i]);
                RxPlacement p;
                qmx_rx_place(list.data(), (int)list.size(), &p);
                expect(t.dial ? p.refusal == nullptr && p.radio_dial_hz == t.dial : p.refusal != nullptr && p.n == 0, t.what);
                for (int c = 0; c < p.n; ++c) {
                    expect((int64_t)p.placed[c].stream_hz + p.placed[c].center_hz == (int64_t)list[c].dial_hz + 1500 &&
                               p.placed[c].stream_hz == p.radio_dial_hz - 12000,
                           t.what);
                }
            } while (std::next_permutation(order.begin(), order.end()));
        }
        // The first channel no dial holds beside those before it is the one refused, so those before it can be kept.
        const RxChannel three[] = {{14074000, RxMode::FT8}, {14090000, RxMode::FT8}, {7074000, RxMode::FT8}};
        RxPlacement p;
        qmx_rx_place(three, 3, &p);
        expect(p.refused == 2, "the third is refused");
        qmx_rx_place(three, p.refused, &p);
        expect(p.refusal == nullptr && p.radio_dial_hz == 14084000, "and the two before it are placed");
        const RxChannel lo[] = {{14035000, RxMode::FT8}, {14074000, RxMode::FT8}, {14054000, RxMode::FT4}};
        qmx_rx_place(lo, 3, &p);
        expect(p.refused == 2 && strcmp(p.refusal, "no QMX dial hears all these channels") == 0,
               "one the LO covers is refused without blaming the distance");
    }
    if (g_fails == 0) printf("qmx_iq_channel: all checks passed\n");
    return g_fails ? 1 : 0;
}
