// hl2_proto: the HL2's Protocol 1 wire format (components/hl2_proto/include/hl2_proto.h), held to golden frames
// from the operator's HL2 on gateware 74.2 (hl2_golden/; docs/roadmap/hl2-support.md, Facts; row mg9c).

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "hl2_proto.h"

static int g_fails = 0;

static void expect(bool ok, const char* msg)
{
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

// A golden file: hex bytes separated by white space; a line starting with '#' is a comment.
static std::vector<uint8_t> load_hex(const char* path)
{
    std::vector<uint8_t> bytes;
    FILE* f = fopen(path, "r");
    if (!f) {
        fprintf(stderr, "FAIL: cannot open %s\n", path);
        ++g_fails;
        return bytes;
    }
    char line[512];
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#') {
            continue;
        }
        const char* p = line;
        unsigned v;
        int n;
        while (sscanf(p, "%2x%n", &v, &n) == 1) {
            bytes.push_back(static_cast<uint8_t>(v));
            p += n;
            while (*p == ' ') {
                ++p;
            }
        }
    }
    fclose(f);
    return bytes;
}

static void test_discovery()
{
    uint8_t req[HL2_DISCOVERY_REQUEST_LEN + 1];
    expect(hl2_encode_discovery_request(req, sizeof req) == 63, "the discovery request is 63 bytes");
    expect(req[0] == 0xEF && req[1] == 0xFE && req[2] == 0x02, "and starts EF FE 02");
    bool zeros = true;
    for (size_t i = 3; i < 63; ++i) {
        zeros = zeros && req[i] == 0;
    }
    expect(zeros, "then 60 zeros");
    expect(hl2_encode_discovery_request(req, 62) == 0, "a short buffer is refused");

    std::vector<uint8_t> a = load_hex("hl2_golden/discovery_reply_2026-10-30.hex");
    Hl2DiscoveryReply r{};
    expect(a.size() == 60 && hl2_parse_discovery_reply(a.data(), a.size(), &r), "the 2026-10-30 reply parses");
    expect(!r.running, "stopped");
    expect(r.gateware_major == 74 && r.gateware_minor == 2, "gateware 74.2");
    expect(r.board_id == HL2_BOARD_ID && r.board == 5 && r.receivers == 4, "an HL2, BOARD 5, 4 receivers");
    expect(r.static_ip[0] == 0 && r.static_ip[3] == 0, "no static IP stored");
    expect(r.temperature_code == 0x3D3 && std::fabs(hl2_temperature_c(r.temperature_code) - 27.92f) < 0.01f,
           "temperature 27.9 C (SparkSDR showed 27.8 the same hour)");
    expect(r.forward_code == 10 && r.reverse_code == 11, "forward 10, reverse 11 at rest");
    expect(r.response_control == 0x03, "the clip count had saturated after streaming with an antenna");
    expect(r.tx_buffer_latency_ms == 10 && r.ptt_hang_ms == 4, "the power-on transmit settings");

    std::vector<uint8_t> b = load_hex("hl2_golden/discovery_reply_2026-11-03.hex");
    expect(b.size() == 60 && hl2_parse_discovery_reply(b.data(), b.size(), &r), "the 2026-11-03 reply parses");
    expect(r.response_control == 0 && r.temperature_code == 0x3B4 && r.reverse_code == 12,
           "no clip just after power-on; 25.5 C");

    expect(!hl2_parse_discovery_reply(b.data(), 59, &r), "a short reply is refused");
    std::vector<uint8_t> c = b;
    c[10] = 0x01;
    expect(!hl2_parse_discovery_reply(c.data(), c.size(), &r), "a board that is not an HL2 is refused");
    c = b;
    c[2] = 0x04;
    expect(!hl2_parse_discovery_reply(c.data(), c.size(), &r), "an unknown status is refused");
}

static void test_start_stop()
{
    uint8_t p[HL2_START_STOP_LEN];
    expect(hl2_encode_start(p, sizeof p) == 64 && p[2] == 0x04 && p[3] == 0x01 && p[63] == 0, "start: EF FE 04 01");
    expect(hl2_encode_stop(p, sizeof p) == 64 && p[2] == 0x04 && p[3] == 0x00, "stop: EF FE 04 00");
    expect(hl2_encode_start(p, 63) == 0, "a short buffer is refused");
}

static bool frame_is_receive_only(const uint8_t* frame)
{
    if ((frame[3] & 0x01) != 0) {
        return false;  // MOX
    }
    for (size_t i = 8; i < HL2_FRAME_LEN; ++i) {
        if (frame[i] != 0) {
            return false;  // a transmit sample
        }
    }
    return true;
}

static void test_control_packet()
{
    Hl2Register cfg{}, nco{}, lna{};
    expect(hl2_config_register(Hl2RxRate::Rate48k, 1, &cfg), "one receiver at 48 kHz");
    expect(hl2_nco_register(0, 14074000, &nco), "receiver 1 at 14.074 MHz");

    std::vector<uint8_t> golden = load_hex("hl2_golden/ep2_rx_config_seq0.hex");
    uint8_t pkt[HL2_PACKET_LEN];
    expect(hl2_encode_control_packet(0, cfg, nco, pkt, sizeof pkt) == HL2_PACKET_LEN, "the packet encodes");
    expect(golden.size() == HL2_PACKET_LEN && memcmp(pkt, golden.data(), HL2_PACKET_LEN) == 0,
           "byte for byte the packet the HL2 streamed on");
    expect(frame_is_receive_only(pkt + 8) && frame_is_receive_only(pkt + 8 + HL2_FRAME_LEN),
           "MOX clear and transmit samples zero in both frames");

    expect(hl2_config_register(Hl2RxRate::Rate48k, 4, &cfg) && cfg.value == ((3u << 3) | (1u << 2)),
           "four receivers: last receiver 3, duplex");
    // b6 puts the receive high-pass in line: Quisk's own table for the board, 0x42 0x44 0x44 0x48 0x48 0x50 0x50
    // 0x60 0x60 from 80 m to 10 m and 0x01 on 160 m (Hermes_BandDict).
    expect(hl2_n2adr_receive_filters(7074000) == 0x44, "40 m: the 60/40 m low-pass, and b6 for the high-pass");
    expect(hl2_n2adr_receive_filters(14074000) == 0x48 && hl2_n2adr_receive_filters(28074000) == 0x60 &&
               hl2_n2adr_receive_filters(10136000) == 0x48 && hl2_n2adr_receive_filters(18100000) == 0x50 &&
               hl2_n2adr_receive_filters(21074000) == 0x50 && hl2_n2adr_receive_filters(24915000) == 0x60,
           "30 m to 10 m: their low-passes, the high-pass in line");
    expect(hl2_n2adr_receive_filters(3573000) == 0x42 && hl2_n2adr_receive_filters(5357000) == 0x44,
           "80 m and 60 m: their low-passes, the high-pass in line (it passes them)");
    expect(hl2_n2adr_receive_filters(1840000) == 0x01, "160 m: its low-pass alone, the high-pass out of line: it would cost 17 dB there");
    expect(hl2_config_register(Hl2RxRate::Rate48k, 1, &cfg, 0x41) && ((cfg.value >> 17) & 0x7F) == 0x41 &&
               !(cfg.value & (1u << 16)),
           "the filter byte lands in [23:17], clear of PA enable [16]");
    {
        uint8_t pkt2[HL2_PACKET_LEN];
        Hl2Register n{};
        hl2_nco_register(0, 7074000, &n);
        expect(hl2_encode_control_packet(2, cfg, n, pkt2, sizeof pkt2) == HL2_PACKET_LEN,
               "a config with filters is a receive register");
    }
    expect(hl2_config_register(Hl2RxRate::Rate384k, 1, &cfg) && (cfg.value >> 24) == 3, "384 kHz is rate 3");
    expect(!hl2_config_register(Hl2RxRate::Rate48k, 0, &cfg) && !hl2_config_register(Hl2RxRate::Rate48k, 5, &cfg),
           "0 or 5 receivers are refused");
    expect(hl2_nco_register(3, 7074000, &nco) && nco.address == 0x05, "receiver 4's NCO is register 0x05");
    expect(!hl2_nco_register(4, 7074000, &nco), "a fifth receiver is refused");
    expect(!hl2_nco_register(0, 38400001, &nco), "above 38.4 MHz is refused");
    expect(hl2_lna_register(-12, &lna) && lna.value == 0x40, "LNA -12 dB is direct-mode code 0");
    expect(hl2_lna_register(48, &lna) && lna.value == 0x40 + 60, "LNA +48 dB is code 60");
    expect(!hl2_lna_register(49, &lna) && !hl2_lna_register(-13, &lna), "outside -12..+48 dB is refused");

    // Receive only: nothing that keys or drives the radio can be encoded.
    hl2_config_register(Hl2RxRate::Rate48k, 1, &cfg);
    const Hl2Register refused[] = {
        {0x00, cfg.value | (1u << 16)},  // register 0x00 with the PA's EER mode
        {0x00, cfg.value | (1u << 11)},  // or band volts, which switches off the over-temperature cut-out
        {0x00, cfg.value | (1u << 13)},  // or any other bit hl2_config_register() does not make
        {0x01, 14074000},                // TX NCO
        {0x09, 0xF0000000},              // drive level
        {0x0e, 3u << 14},                // the gain while keyed
        {0x17, 31u << 8},                // PTT hang 31, no auto-unkey
        {0x39, 1u << 27},                // watchdog disable
        {0x06, 7074000},                 // receiver 5's NCO
    };
    for (const Hl2Register& r : refused) {
        expect(hl2_encode_control_packet(1, r, cfg, pkt, sizeof pkt) == 0, "a non-receive register is refused");
        expect(hl2_encode_control_packet(1, cfg, r, pkt, sizeof pkt) == 0, "in either frame");
    }
    expect(hl2_encode_control_packet(1, cfg, cfg, pkt, HL2_PACKET_LEN - 1) == 0, "a short buffer is refused");
}

// One transmit sample of a packet, as the HL2 reads it: 16-bit L, R, I, Q, 63 to a frame.
static int16_t tx_sample(const uint8_t* pkt, int index, int field)
{
    const uint8_t* frame = pkt + 8 + (index / 63) * HL2_FRAME_LEN;
    const uint8_t* at = frame + 8 + 8 * (index % 63) + 2 * field;
    return static_cast<int16_t>((at[0] << 8) | at[1]);
}

static void test_tx_packet()
{
    Hl2Register cfg{}, rx_nco{}, tx_nco{}, drive{}, buffer{};
    hl2_config_register(Hl2RxRate::Rate48k, 1, &cfg, 0x04);
    hl2_nco_register(0, 7074000, &rx_nco);
    expect(hl2_tx_nco_register(7074000, &tx_nco) && tx_nco.address == 0x01 && tx_nco.value == 7074000,
           "the transmit NCO is register 0x01, in hertz");
    expect(!hl2_tx_nco_register(38400001, &tx_nco), "above 38.4 MHz is refused");
    hl2_tx_nco_register(7074000, &tx_nco);
    expect(hl2_tx_drive_register(0, &drive) && drive.address == 0x09 && drive.value == (1u << 19),
           "drive step 0: register 0x09 with the PA on and nothing else");
    expect(hl2_tx_drive_register(15, &drive) && drive.value == (0xF0000000u | (1u << 19)), "step 15 is [31:28] full");
    expect(!hl2_tx_drive_register(16, &drive) && !hl2_tx_drive_register(-1, &drive), "a step outside 0..15 is refused");
    expect(hl2_tx_buffer_register(40, 12, &buffer) && buffer.address == 0x17 && buffer.value == ((12u << 8) | 40u),
           "40 ms of latency and a 12 ms hang: register 0x17, hang in [12:8]");
    expect(!hl2_tx_buffer_register(40, 31, &buffer), "a hang of 31, which never unkeys, is refused");
    expect(!hl2_tx_buffer_register(40, 0, &buffer) && !hl2_tx_buffer_register(0, 12, &buffer) &&
               !hl2_tx_buffer_register(128, 12, &buffer) && !hl2_tx_buffer_register(40, 32, &buffer),
           "and so are a hang or a latency of nothing, or beyond their fields");
    hl2_tx_buffer_register(40, 12, &buffer);
    hl2_tx_drive_register(3, &drive);
    Hl2Register tx_lna{};
    expect(hl2_tx_lna_register(-12, &tx_lna) && tx_lna.address == 0x0e && tx_lna.value == 0xC000,
           "the gain while keyed is register 0x0e: -12 dB is code 0 in [13:8], under enable [15] and direct mode [14]");
    expect(hl2_tx_lna_register(48, &tx_lna) && tx_lna.value == (0xC000u | (60u << 8)) && !hl2_tx_lna_register(49, &tx_lna) &&
               !hl2_tx_lna_register(-13, &tx_lna),
           "+48 dB is code 60, and outside -12..+48 dB is refused");
    hl2_tx_lna_register(-12, &tx_lna);

    // Not keyed: the transmit registers go out, with MOX clear and no samples.
    uint8_t pkt[HL2_PACKET_LEN];
    expect(hl2_encode_tx_packet(7, tx_nco, drive, nullptr, pkt, sizeof pkt) == HL2_PACKET_LEN &&
               hl2_encode_tx_packet(7, tx_lna, tx_nco, nullptr, pkt, sizeof pkt) == HL2_PACKET_LEN &&
               hl2_encode_tx_packet(7, buffer, cfg, nullptr, pkt, sizeof pkt) == HL2_PACKET_LEN,
           "the transmit registers encode in a transmit packet");
    expect(frame_is_receive_only(pkt + 8) && frame_is_receive_only(pkt + 8 + HL2_FRAME_LEN),
           "and with no samples given, MOX is clear and the samples are zero");
    uint8_t rx_pkt[HL2_PACKET_LEN];
    hl2_encode_control_packet(9, cfg, rx_nco, rx_pkt, sizeof rx_pkt);
    hl2_encode_tx_packet(9, cfg, rx_nco, nullptr, pkt, sizeof pkt);
    expect(memcmp(pkt, rx_pkt, sizeof pkt) == 0, "an unkeyed transmit packet of receive registers is the receive packet");

    // Keyed: MOX in both frames, and 126 samples where the HL2 reads them.
    int16_t iq[2 * HL2_TX_SAMPLES_PER_PACKET];
    for (int k = 0; k < HL2_TX_SAMPLES_PER_PACKET; ++k) {
        iq[2 * k] = static_cast<int16_t>(1000 + k);
        iq[2 * k + 1] = static_cast<int16_t>(-2000 - k);
    }
    iq[0] = 32767;
    iq[1] = -32768;
    expect(hl2_encode_tx_packet(0x01020304, cfg, tx_nco, iq, pkt, sizeof pkt) == HL2_PACKET_LEN, "a keyed packet encodes");
    expect(pkt[0] == 0xEF && pkt[1] == 0xFE && pkt[2] == 0x01 && pkt[3] == 0x02 && pkt[4] == 1 && pkt[5] == 2 &&
               pkt[6] == 3 && pkt[7] == 4,
           "with the downstream header and its sequence number");
    expect(pkt[8 + 3] == 0x01 && pkt[8 + HL2_FRAME_LEN + 3] == ((0x01 << 1) | 0x01),
           "MOX set in both frames, beside each frame's register address");
    expect(pkt[8 + HL2_FRAME_LEN + 4] == 0x00 && pkt[8 + HL2_FRAME_LEN + 5] == 0x6B && pkt[8 + HL2_FRAME_LEN + 6] == 0xF0 &&
               pkt[8 + HL2_FRAME_LEN + 7] == 0xD0,
           "and the register's value: 7,074,000 is 00 6B F0 D0");
    bool placed = tx_sample(pkt, 0, 2) == 32767 && tx_sample(pkt, 0, 3) == -32768;
    bool silent_audio = true;
    for (int k = 0; k < HL2_TX_SAMPLES_PER_PACKET; ++k) {
        placed = placed && (k == 0 || (tx_sample(pkt, k, 2) == 1000 + k && tx_sample(pkt, k, 3) == -2000 - k));
        silent_audio = silent_audio && tx_sample(pkt, k, 0) == 0 && tx_sample(pkt, k, 1) == 0;
    }
    expect(placed, "every sample lands as big-endian I then Q, 63 to a frame, the second frame carrying on from the first");
    expect(silent_audio, "and the left and right audio words stay zero");
    expect(pkt[8 + 8 + 4] == 0x7F && pkt[8 + 8 + 5] == 0xFF && pkt[8 + 8 + 6] == 0x80 && pkt[8 + 8 + 7] == 0x00,
           "full scale is 7F FF, and its negative 80 00");

    // What would take away a protection of the gateware's own is refused, keyed or not.
    const Hl2Register refused[] = {
        {0x17, (31u << 8) | 40u},              // a PTT hang of 31: keyed until told otherwise
        {0x17, 40u},                           // no hang at all
        {0x17, (12u << 8) | 40u | (1u << 16)}, // a bit the register does not have
        {0x39, 0x09000000},                    // the watchdog off
        {0x39, 0x08000000},                    // register 0x39 at all
        {0x09, (1u << 19) | (1u << 23)},       // VNA mode
        {0x09, (1u << 19) | (1u << 20)},       // a tune request
        {0x09, (1u << 19) | (1u << 18)},       // the T/R relay disabled
        {0x09, 0xF0000000},                    // drive with the PA off: not a register this file makes
        {0x00, cfg.value | (1u << 11)},        // band volts: no over-temperature cut-out
        {0x00, cfg.value | (1u << 16)},        // the PA's EER mode
        {0x01, 38400001},                      // a transmit NCO beyond the radio
        {0x0e, 1u << 15},                      // the keyed gain's enable without direct mode: not as this file makes it
        {0x0e, (3u << 14) | (61u << 8)},       // a gain code past +48 dB
        {0x0e, (3u << 14) | 1u},               // a bit the register does not have
        {0x10, 1u << 8},                       // a register this file does not know
    };
    for (const Hl2Register& r : refused) {
        expect(hl2_encode_tx_packet(1, r, cfg, iq, pkt, sizeof pkt) == 0, "a register that removes a protection is refused");
        expect(hl2_encode_tx_packet(1, cfg, r, nullptr, pkt, sizeof pkt) == 0, "in either frame, keyed or not");
    }
    expect(hl2_encode_tx_packet(1, cfg, cfg, iq, pkt, HL2_PACKET_LEN - 1) == 0, "a short buffer is refused");

    // The transmit filter: the one low-pass built for where the whole signal sits, or none.
    expect(hl2_n2adr_transmit_filter(7075000, 7075050) == 0x04 && hl2_n2adr_transmit_filter(14075000, 14075050) == 0x08,
           "40 m goes through the 60/40 m low-pass, 20 m through the 30/20 m one");
    expect(hl2_n2adr_transmit_filter(1841000, 1841050) == 0x01 && hl2_n2adr_transmit_filter(3574000, 3574050) == 0x02 &&
               hl2_n2adr_transmit_filter(5358000, 5358050) == 0x04 && hl2_n2adr_transmit_filter(10137000, 10137050) == 0x08 &&
               hl2_n2adr_transmit_filter(18101000, 18101050) == 0x10 && hl2_n2adr_transmit_filter(21075000, 21075050) == 0x10 &&
               hl2_n2adr_transmit_filter(24916000, 24916050) == 0x20 && hl2_n2adr_transmit_filter(28075000, 28075050) == 0x20,
           "and every FT8 dial from 160 to 10 m has its filter");
    expect(hl2_n2adr_transmit_filter(9000000, 9000050) == 0 && hl2_n2adr_transmit_filter(50314000, 50314050) == 0 &&
               hl2_n2adr_transmit_filter(1000000, 1000050) == 0 && hl2_n2adr_transmit_filter(4500000, 4500050) == 0,
           "between the filters' bands, below them and on 6 m there is none");

    // A sweep's carrier, asked for by frequency: from there up, or down from a filter's top edge.
    expect(hl2_n2adr_carrier_low_hz(14000000, 32) == 14000000 && hl2_n2adr_carrier_low_hz(14074000, 32) == 14074000,
           "a carrier inside a band and at its bottom edge sits from the frequency up");
    expect(hl2_n2adr_carrier_low_hz(14350000, 32) == 14349968 && hl2_n2adr_carrier_low_hz(7300000, 32) == 7299968 &&
               hl2_n2adr_carrier_low_hz(29700000, 32) == 29699968,
           "at a filter's top edge it sits just under, so the band's last point is still measured");
    expect(hl2_n2adr_carrier_low_hz(14350001, 32) == 0 && hl2_n2adr_carrier_low_hz(9000000, 32) == 0 &&
               hl2_n2adr_carrier_low_hz(50313000, 32) == 0 && hl2_n2adr_carrier_low_hz(1799999, 32) == 0 &&
               hl2_n2adr_carrier_low_hz(0, 32) == 0 && hl2_n2adr_carrier_low_hz(20, 32) == 0,
           "and where no filter is built for it, above an edge, between bands, on 6 m, there is no carrier");
    expect(hl2_n2adr_transmit_filter(7299990, 7300040) == 0 && hl2_n2adr_transmit_filter(10099990, 10100040) == 0 &&
               hl2_n2adr_transmit_filter(7299950, 7300000) == 0x04,
           "a signal with either edge outside has none; one that ends on the edge has");
    expect(hl2_n2adr_transmit_filter(7076000, 7075000) == 0, "and so has a signal given backwards");

    // Receivers on several bands: the low-pass for the highest, the high-pass only while the lowest is above it.
    expect(hl2_n2adr_receive_filters_span(7074000, 7074000) == hl2_n2adr_receive_filters(7074000) &&
               hl2_n2adr_receive_filters_span(1840000, 1840000) == hl2_n2adr_receive_filters(1840000),
           "one frequency: the byte it always had");
    expect(hl2_n2adr_receive_filters_span(3573000, 7074000) == 0x44 && hl2_n2adr_receive_filters_span(7074000, 3573000) == 0x44,
           "80 m with 40 m: 40 m's low-pass, which 80 m passes too, either way round");
    expect(hl2_n2adr_receive_filters_span(7074000, 10136000) == 0x48 && hl2_n2adr_receive_filters_span(7074000, 28074000) == 0x60,
           "40 m with 30 m: 30/20 m's low-pass; with 10 m, 12/10 m's");
    expect(hl2_n2adr_receive_filters_span(1840000, 7074000) == 0x04,
           "160 m with 40 m: 40 m's low-pass and no high-pass, which would cost 160 m 17 dB");
    // May a signal be transmitted with a filter byte in line? Only under the low-pass built for it. Every pair of
    // bands received at once, and a transmission on each of the two.
    const uint32_t dials[] = {1840000, 3573000, 5357000, 7074000, 10136000, 14074000, 18100000, 21074000, 24915000, 28074000};
    const int n_dials = sizeof dials / sizeof dials[0];
    for (int a = 0; a < n_dials; ++a) {
        for (int b = 0; b < n_dials; ++b) {
            const uint8_t in_line = hl2_n2adr_receive_filters_span(dials[a], dials[b]);
            const uint32_t low = dials[a] < dials[b] ? dials[a] : dials[b], high = dials[a] < dials[b] ? dials[b] : dials[a];
            const bool same_filter = hl2_n2adr_transmit_filter(low + 1000, low + 1050) ==
                                     hl2_n2adr_transmit_filter(high + 1000, high + 1050);
            expect(hl2_n2adr_may_transmit(in_line, high + 1000, high + 1050),
                   "the higher of two bands received may be transmitted on: its low-pass is the one in line");
            expect(hl2_n2adr_may_transmit(in_line, low + 1000, low + 1050) == same_filter,
                   "the lower may only where the two share a low-pass: else its harmonics would pass");
        }
    }
    expect(!hl2_n2adr_may_transmit(hl2_n2adr_receive_filters_span(7074000, 14074000), 7075000, 7075050),
           "40 m is not transmitted through 20 m's low-pass");
    expect(hl2_n2adr_may_transmit(0x04, 7075000, 7075050) && hl2_n2adr_may_transmit(0x44, 7075000, 7075050),
           "the high-pass bit does not matter");
    expect(!hl2_n2adr_may_transmit(0x00, 7075000, 7075050) && !hl2_n2adr_may_transmit(0x0C, 7075000, 7075050) &&
               !hl2_n2adr_may_transmit(0x44, 9000000, 9000050),
           "no filter in line, two in line, or a signal no filter is built for: refused");
    const uint32_t bands[][2] = {{1800000, 2000000},   {3500000, 4000000},   {5250000, 7300000},
                                 {10100000, 14350000}, {18068000, 21450000}, {24890000, 29700000}};
    bool same = true;
    for (const auto& band : bands) {
        for (uint32_t hz = band[0]; hz + 50 <= band[1]; hz += 1000) {
            same = same && hl2_n2adr_transmit_filter(hz, hz + 50) == (hl2_n2adr_receive_filters(hz) & 0x3F);
        }
    }
    expect(same, "wherever a filter covers the signal, it is the low-pass receive already has in line there");
}

static void test_tx_telemetry()
{
    Hl2Telemetry t{};
    Hl2Status s{};
    s.address = 0;
    s.data[0] = 0x1E;         // C1 as an HL2 sends it with TX allowed and no clip: 000111 1 0
    s.data[2] = 0x80 | 0x3C;  // C3: recovery, and 60 units of 32 samples waiting
    s.data[3] = 74;
    hl2_apply_status(s, &t);
    expect(t.tx_fifo_recovery && t.tx_fifo_count == 60 && hl2_tx_fifo_samples(t) == 1920 && !t.tx_inhibited,
           "address 0: the transmit FIFO's recovery flag and its count, 60 units being 1,920 samples");
    s.data[0] = 0x1C;
    s.data[2] = 0x7F;
    hl2_apply_status(s, &t);
    expect(!t.tx_fifo_recovery && hl2_tx_fifo_samples(t) == 4064 && t.tx_inhibited,
           "the count's most is 4,064; C1[1] clear is the TX inhibit input");

    // The N2ADR E3 board's own calibration (hl2_proto.h): its points, volts linear between them.
    expect(fabsf(hl2_power_watts(3382.79f) - 4.97913f) < 1e-4f && fabsf(hl2_power_watts(1196.59f) - 0.66548f) < 1e-5f &&
               fabsf(hl2_power_watts(25.87f) - 0.00255f) < 1e-6f,
           "a table point reads its own watts: code 3,383 is 4.98 W, code 1,197 is 0.665 W");
    expect(fabsf(hl2_power_watts(400) - 0.0958f) < 0.0005f && fabsf(hl2_power_watts(1121) - 0.589f) < 0.001f,
           "between points volts are linear: code 400 is 0.096 W, where a square law through the top says 0.070");
    expect(fabsf(hl2_power_watts(4070) - 7.208f) < 0.002f && fabsf(hl2_power_watts(4095) - 7.296f) < 0.002f,
           "over the top point power goes as the code squared: code 4,070 is 7.21 W");
    expect(hl2_power_watts(0) == 0.0f && hl2_power_watts(-3.0f) == 0.0f, "no code, no power");
    bool rises = true;
    for (int code = 1; code <= 4095; ++code) {
        rises = rises && hl2_power_watts(static_cast<float>(code)) > hl2_power_watts(static_cast<float>(code - 1));
    }
    expect(rises, "and every code reads more than the one below it");

    expect(hl2_swr(3000, 0) == 1.0f, "no reverse reading is 1.0");
    expect(fabsf(hl2_swr(3382.79f, 1196.59f) - 2.1525f) < 0.001f && fabsf(hl2_swr(1196.59f, 3382.79f) - 2.1525f) < 0.001f,
           "0.665 W back of 4.98 W is 2.15, whichever word is forward");
    expect(fabsf(hl2_swr(1121, 518) - 3.0f) < 0.02f,
           "a quarter of 0.59 W back is 3.0: the codes' own ratio, 0.46, would have said 2.7");
    expect(fabsf(hl2_swr(400, 200) - 3.80f) < 0.03f, "and at 0.1 W half the code back is 3.8, not 3.0");
    expect(hl2_swr(3000, 3000) == 99.9f && hl2_swr(0, 0) == 99.9f && hl2_swr(4095, 4090) == 99.9f,
           "all of it back, or nothing forward, is the cap, 99.9");
    expect(fabsf(hl2_pa_current_a(2000) - 1.0108f) < 0.001f && hl2_pa_current_a(0) == 0.0f,
           "the bias code is PA current: code 2,000 is 1.01 A");
}

static void test_rx_packet()
{
    std::vector<uint8_t> p = load_hex("hl2_golden/ep6_1rx_48k_2026-11-03.hex");
    expect(p.size() == HL2_PACKET_LEN, "the golden receive packet is 1032 bytes");
    if (p.size() != HL2_PACKET_LEN) {
        return;
    }
    expect(hl2_samples_per_frame(1) == 63 && hl2_samples_per_frame(4) == 19, "63 samples a frame for 1, 19 for 4");
    expect(hl2_samples_per_frame(0) == 0 && hl2_samples_per_frame(5) == 0, "no receiver count outside 1..4");

    Hl2RxPacket pkt{};
    int32_t iq[2 * 4 * 2 * 63];
    expect(hl2_parse_rx_packet(p.data(), p.size(), 1, &pkt, iq, 252), "it parses for one receiver");
    expect(pkt.sequence == 100 && pkt.samples == 126, "sequence 100, 126 samples");
    expect(iq[0] == 72 && iq[1] == -106 && iq[2] == 29 && iq[3] == -28, "the first samples, sign-extended");
    expect(iq[124] == -11 && iq[125] == -82, "frame 1's last sample");
    expect(iq[126] == 1 && iq[127] == -7 && iq[250] == 22 && iq[251] == -34, "frame 2's first and last");

    expect(!pkt.status[0].command_response && pkt.status[0].address == 3 && !pkt.status[0].ptt,
           "frame 1 carries status address 3");
    expect(pkt.status[1].address == 0 && !pkt.status[1].ptt, "frame 2 carries address 0, PTT off");
    Hl2Telemetry t{};
    hl2_apply_status(pkt.status[0], &t);
    hl2_apply_status(pkt.status[1], &t);
    expect(t.seen == 0x09, "addresses 0 and 3 seen");
    expect(!t.adc_clipped && !t.tx_inhibited && t.gateware_major == 74, "no clip, not inhibited, gateware 74");
    expect(t.tx_fifo_recovery && t.tx_fifo_count == 0, "C3 0x80: the TX FIFO recovery flag set, count 0");

    Hl2Status s1{false, false, 1, {0x03, 0xCF, 0x00, 0x0A}};  // address 1 from the same capture
    Hl2Status s2{false, false, 2, {0x00, 0x0C, 0x00, 0x00}};
    hl2_apply_status(s1, &t);
    hl2_apply_status(s2, &t);
    expect(t.temperature_code == 0x3CF && t.forward_code == 10 && t.reverse_code == 12 && t.bias_code == 0,
           "addresses 1 and 2: temperature, forward, reverse, bias");
    Hl2Status unread{false, false, 1, {0x00, 0x00, 0x00, 0x1C}};  // as the HL2 sends just after it is keyed
    hl2_apply_status(unread, &t);
    expect(t.temperature_code == 0x3CF && t.forward_code == 28,
           "a temperature word of 0 is no reading: the last one stands, and the power beside it is still taken");
    Hl2Status cmd{true, true, 0x3A, {0xFF, 0xFF, 0xFF, 0xFF}};
    hl2_apply_status(cmd, &t);
    expect(t.ptt && t.reverse_code == 12, "a command response changes only PTT");

    expect(hl2_parse_rx_packet(p.data(), p.size(), 4, &pkt, iq, sizeof iq / sizeof iq[0]) && pkt.samples == 38,
           "four receivers: 38 samples each");
    expect(!hl2_parse_rx_packet(p.data(), p.size(), 1, &pkt, iq, 251), "too small an I/Q buffer is refused");
    expect(!hl2_parse_rx_packet(p.data(), p.size() - 1, 1, &pkt, iq, 252), "a short packet is refused");
    std::vector<uint8_t> bad = p;
    bad[3] = 0x02;
    expect(!hl2_parse_rx_packet(bad.data(), bad.size(), 1, &pkt, iq, 252), "a downstream endpoint is refused");
    bad = p;
    bad[8 + HL2_FRAME_LEN + 1] = 0x00;
    expect(!hl2_parse_rx_packet(bad.data(), bad.size(), 1, &pkt, iq, 252), "a lost frame sync is refused");
}

static void test_sequence()
{
    Hl2SequenceTracker t{};
    expect(hl2_sequence_note(&t, 500) == 0, "the first packet sets the start");
    expect(hl2_sequence_note(&t, 501) == 0 && t.gaps == 0, "the next one is no gap");
    expect(hl2_sequence_note(&t, 505) == 3 && t.gaps == 1 && t.lost == 3, "502-504 lost: one gap of 3");
    expect(hl2_sequence_note(&t, 503) == 0 && t.out_of_order == 1 && t.lost == 3, "a late 503 is out of order");
    expect(hl2_sequence_note(&t, 505) == 0 && t.out_of_order == 2, "a duplicate is out of order");
    expect(hl2_sequence_note(&t, 506) == 0 && t.gaps == 1, "and the stream goes on");

    Hl2SequenceTracker w{};
    hl2_sequence_note(&w, 0xFFFFEu);  // the HL2 counts in 20 bits (usopenhpsdr1.v:89)
    expect(hl2_sequence_note(&w, 0xFFFFFu) == 0, "up to the top of 20 bits");
    expect(hl2_sequence_note(&w, 0) == 0 && w.gaps == 0 && w.out_of_order == 0, "wraps to 0 with no gap, not late");
    expect(hl2_sequence_note(&w, 2) == 1 && w.lost == 1, "a gap just past the wrap");
    expect(hl2_sequence_note(&w, 0xFFFFFu) == 0 && w.out_of_order == 1, "the packet before the wrap, again: late");
}

static void test_link_local()
{
    const uint8_t hl2_mac[6] = {0x00, 0x1c, 0xc0, 0xa2, 0x13, 0xdd};
    uint8_t ip[4];
    hl2_link_local_ipv4(hl2_mac, false, ip);
    expect(ip[0] == 169 && ip[1] == 254 && ip[2] == 19 && ip[3] == 221,
           "the HL2's own: 169.254.19.221, as it answered on 2026-11-03");
    const uint8_t low[6] = {1, 2, 3, 4, 0x00, 0x07};
    hl2_link_local_ipv4(low, false, ip);
    expect(ip[2] == 0, "the HL2 does not avoid 169.254.0.x");
    hl2_link_local_ipv4(low, true, ip);
    expect(ip[2] == 1 && ip[3] == 7, "our boards do: 169.254.1.7");
    const uint8_t high[6] = {1, 2, 3, 4, 0xFF, 0x07};
    hl2_link_local_ipv4(high, true, ip);
    expect(ip[2] == 254, "and 169.254.255.x becomes 169.254.254.x");
}

// The N2ADR's relays read back: the one command to an I2C bus the encoders send, and what an answer says.
static void test_n2adr_readback()
{
    Hl2Register read{};
    hl2_n2adr_readback_register(&read);
    expect(read.address == 0x3d && read.value == 0x07200900u && read.request,
           "the read: register 0x3d, C1 0x07 a read, the chip 0x20, its register 0x09, an answer asked for");
    Hl2Register cfg{}, nco{};
    hl2_config_register(Hl2RxRate::Rate48k, 2, &cfg, 0x44);
    hl2_nco_register(0, 7074000, &nco);
    uint8_t packet[HL2_PACKET_LEN];
    expect(hl2_encode_control_packet(7, cfg, read, packet, sizeof packet) == HL2_PACKET_LEN, "receive's encoder sends it");
    const uint8_t* second = packet + 8 + HL2_FRAME_LEN;
    expect(second[3] == 0xFA && second[4] == 0x07 && second[5] == 0x20 && second[6] == 0x09 && second[7] == 0x00,
           "as C0 0xFA (the request bit, register 0x3d, MOX clear) and C1..C4 07 20 09 00");
    expect(packet[8 + 3] == 0x00, "and the register beside it goes without the request bit");
    int16_t iq[2 * HL2_TX_SAMPLES_PER_PACKET] = {};
    expect(hl2_encode_tx_packet(7, nco, read, iq, packet, sizeof packet) == HL2_PACKET_LEN, "and so does transmit's");

    // Nothing else reaches either I2C bus, and no other register is sent as a request.
    const Hl2Register refused[] = {
        {0x3d, 0x06200a44u, true},   // a write to the chip
        {0x3d, 0x06200a44u, false},
        {0x3d, 0x07200900u, false},  // the read with no answer asked for
        {0x3d, 0x072c0000u, true},   // a read of another chip on the bus
        {0x3d, 0x07200a00u, true},   // or of another register
        {0x3c, 0x07200900u, true},   // the first bus
        {0x00, cfg.value, true},     // a receive register as a request
        {nco.address, nco.value, true},
    };
    for (const Hl2Register& r : refused) {
        expect(hl2_encode_control_packet(7, cfg, r, packet, sizeof packet) == 0, "receive's encoder refuses it");
        expect(hl2_encode_control_packet(7, r, cfg, packet, sizeof packet) == 0, "in either frame");
        expect(hl2_encode_tx_packet(7, nco, r, iq, packet, sizeof packet) == 0, "and transmit's does");
    }
    Hl2Register reused{};
    hl2_n2adr_readback_register(&reused);
    hl2_nco_register(0, 7074000, &reused);
    expect(!reused.request, "a register made over the read asks for no answer");

    // Answers. C1..C4: polarity, direction, latch, pins.
    const auto answer = [](uint8_t c1, uint8_t c2, uint8_t c3, uint8_t c4) {
        Hl2Status s{};
        s.command_response = true;
        s.address = 0x3d;
        s.data[0] = c1;
        s.data[1] = c2;
        s.data[2] = c3;
        s.data[3] = c4;
        return s;
    };
    expect(hl2_n2adr_readback_check(answer(0, 0, 0x44, 0x44), 0x44) == Hl2Readback::Matches, "pins and latch are the byte");
    expect(hl2_n2adr_readback_check(answer(0, 0, 0x44, 0x44), 0x48) == Hl2Readback::Differs, "the byte before a change");
    expect(hl2_n2adr_readback_check(answer(0, 0, 0x48, 0x44), 0x48) == Hl2Readback::Differs, "a latch the pins do not follow");
    expect(hl2_n2adr_readback_check(answer(0, 0, 0x44, 0x48), 0x48) == Hl2Readback::Differs, "or pins the latch does not hold");
    expect(hl2_n2adr_readback_check(answer(0, 0x80, 0x44, 0x44), 0x44) == Hl2Readback::Differs, "a pin that is an input");
    expect(hl2_n2adr_readback_check(answer(0xFF, 0xFF, 0xFF, 0xFF), 0x7F) == Hl2Readback::Differs, "a bus with no chip on it");
    expect(hl2_n2adr_readback_check(answer(0x07, 0x20, 0x09, 0x00), 0x44) == Hl2Readback::Dropped,
           "the request's own bytes: the read met a filter write");
    expect(hl2_n2adr_readback_check(answer(0x07, 0x20, 0x09, 0x00), 0x00) == Hl2Readback::Dropped,
           "which is never taken for relays all open");
    Hl2Status other = answer(0, 0, 0x44, 0x44);
    other.address = 0x3c;
    expect(hl2_n2adr_readback_check(other, 0x44) == Hl2Readback::NotAnAnswer, "an answer to another command");
    Hl2Status word = answer(0, 0, 0x44, 0x44);
    word.command_response = false;
    expect(hl2_n2adr_readback_check(word, 0x44) == Hl2Readback::NotAnAnswer, "a status word");

    // An answer in an upstream packet is parsed as one.
    uint8_t up[HL2_PACKET_LEN] = {0xEF, 0xFE, 0x01, 0x06, 0, 0, 0, 1};
    for (int f = 0; f < 2; ++f) {
        uint8_t* frame = up + 8 + f * HL2_FRAME_LEN;
        frame[0] = frame[1] = frame[2] = 0x7F;
    }
    up[8 + 3] = 0xFA;  // C0: an answer, register 0x3d
    up[8 + 6] = 0x44;
    up[8 + 7] = 0x44;
    Hl2RxPacket pkt{};
    std::vector<int32_t> samples(4 * 2 * 38);
    expect(hl2_parse_rx_packet(up, sizeof up, 2, &pkt, samples.data(), samples.size()), "an upstream packet with an answer");
    expect(hl2_n2adr_readback_check(pkt.status[0], 0x44) == Hl2Readback::Matches, "its first frame matches");
    expect(hl2_n2adr_readback_check(pkt.status[1], 0x44) == Hl2Readback::NotAnAnswer, "its second is a status word");
    Hl2Telemetry telemetry{};
    hl2_apply_status(pkt.status[0], &telemetry);
    expect(telemetry.seen == 0, "and an answer is not read as telemetry");
}

// Listen's gain: kept for each filter byte, for a quarter of an hour, and stepped by how much of a window clipped.
static void test_listen_gain()
{
    Hl2ListenGain g{};
    const int64_t minute = 60LL * 1000 * 1000;
    expect(hl2_listen_gain_start(&g, 0x01, 0) == 20, "nothing kept: it starts at +20 dB");
    hl2_listen_gain_keep(&g, 0x01, 8, 1 * minute);
    expect(hl2_listen_gain_start(&g, 0x01, 2 * minute) == 8, "medium wave again two minutes on: where it settled");
    expect(hl2_listen_gain_start(&g, 0x44, 2 * minute) == 20, "another filter byte has its own, and none yet");
    expect(hl2_listen_gain_start(&g, 0x01, 16 * minute) == 8 && hl2_listen_gain_start(&g, 0x01, 16 * minute + 1) == 20,
           "a quarter of an hour after its last use it is found again from the top");
    hl2_listen_gain_keep(&g, 0x01, 11, 20 * minute);
    expect(hl2_listen_gain_start(&g, 0x01, 21 * minute) == 11, "kept again, it is the newer one");
    // More filter bytes than places: the one kept longest ago goes.
    for (int i = 0; i < kHl2ListenGainBands; ++i) {
        hl2_listen_gain_keep(&g, static_cast<uint8_t>(0x40 + i), -i, (30 + i) * minute);
    }
    expect(hl2_listen_gain_start(&g, 0x01, 38 * minute) == 20, "the oldest gave its place up");
    expect(hl2_listen_gain_start(&g, 0x47, 38 * minute) == -7 && hl2_listen_gain_start(&g, 0x40, 38 * minute) == 0,
           "and the rest are each their own");
    hl2_listen_gain_keep(&g, 0x02, 5, 40 * minute);
    expect(hl2_listen_gain_start(&g, 0x02, 40 * minute) == 5 && hl2_listen_gain_start(&g, 0x40, 40 * minute) == 20 &&
               hl2_listen_gain_start(&g, 0x41, 40 * minute) == -1,
           "a ninth takes the place of the one last used longest ago, and no other");

    using W = Hl2GainWindow;
    expect(hl2_listen_gain_step(20, 0, 100, W::Quarter) == 20 && hl2_listen_gain_step(20, 0, 400, W::Second) == 20 &&
               hl2_listen_gain_step(20, 0, 1600, W::Long) == 20,
           "nothing clipped: no step");
    expect(hl2_listen_gain_step(20, 25, 100, W::Quarter) == 20 && hl2_listen_gain_step(20, 26, 100, W::Quarter) == 14,
           "a quarter second with more than a quarter of it clipped: 6 dB less, at once");
    expect(hl2_listen_gain_step(20, 4, 400, W::Second) == 20 && hl2_listen_gain_step(20, 5, 400, W::Second) == 17,
           "a second with more than 1% clipped: 3 dB less");
    expect(hl2_listen_gain_step(20, 5, 100, W::Quarter) == 20, "which a quarter second alone does not decide");
    expect(hl2_listen_gain_step(20, 200, 400, W::Second) == 14, "a second that clipped heavily is 6 dB too");
    expect(hl2_listen_gain_step(20, 5, 4000, W::Second) == 20 && hl2_listen_gain_step(20, 5, 4000, W::Long) == 17,
           "an ADC that clips now and then, under a second's 1%: 3 dB less after four seconds of it");
    expect(hl2_listen_gain_step(20, 4, 4000, W::Long) == 20 && hl2_listen_gain_step(20, 3, 400, W::Long) == 20,
           "but not for 0.1% or less, nor for fewer than four words however few there were");
    expect(hl2_listen_gain_step(-9, 300, 400, W::Quarter) == -12 && hl2_listen_gain_step(-12, 300, 400, W::Second) == -12,
           "never under -12 dB");
    expect(hl2_listen_gain_step(20, 0, 0, W::Quarter) == 20 && hl2_listen_gain_step(20, 0, 0, W::Long) == 20,
           "no status words: no step");
    expect(!hl2_listen_overloading(1, 100) && hl2_listen_overloading(2, 100) && !hl2_listen_overloading(0, 0),
           "the page is told of overload for a quarter second with more than 1% clipped, not for a stray word");
}

int main()
{
    test_discovery();
    test_start_stop();
    test_control_packet();
    test_tx_packet();
    test_tx_telemetry();
    test_rx_packet();
    test_n2adr_readback();
    test_listen_gain();
    test_sequence();
    test_link_local();
    if (g_fails) {
        fprintf(stderr, "test_hl2_proto: %d failure(s)\n", g_fails);
        return 1;
    }
    printf("test_hl2_proto: ok\n");
    return 0;
}
