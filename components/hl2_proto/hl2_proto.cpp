// hl2_proto.cpp — the HL2's Protocol 1 wire format (hl2_proto.h).

#include <cmath>
#include <cstring>

#include "hl2_proto.h"

namespace {

constexpr uint8_t kMagic0 = 0xEF;
constexpr uint8_t kMagic1 = 0xFE;
constexpr uint8_t kTypeData = 0x01;
constexpr uint8_t kTypeDiscovery = 0x02;
constexpr uint8_t kTypeStartStop = 0x04;
constexpr uint8_t kEndpointDownstream = 0x02;
constexpr uint8_t kEndpointUpstream = 0x06;
constexpr size_t kFrameHeaderLen = 8;  // 7F 7F 7F C0 C1 C2 C3 C4
constexpr size_t kFrameSampleBytes = HL2_FRAME_LEN - kFrameHeaderLen;
constexpr uint32_t kMaxNcoHz = 38400000;
// Register 0x00 as hl2_config_register() makes it: rate, the N2ADR byte, the last receiver, duplex.
constexpr uint32_t kConfigBits = (3u << 24) | (0x7Fu << 17) | (0xFu << 3) | (1u << 2);
// Register 0x09 as hl2_tx_drive_register() makes it: the drive step, and the PA on.
constexpr uint32_t kDriveBits = 0xFu << 28;
constexpr uint32_t kPaOnBit = 1u << 19;

constexpr uint8_t kRegConfig = 0x00;
constexpr uint8_t kRegNcoFirst = 0x02;
constexpr uint8_t kRegNcoLast = kRegNcoFirst + HL2_MAX_RECEIVERS - 1;
constexpr uint8_t kRegLna = 0x0a;
// The second I2C bus, and the read of the N2ADR's MCP23008 from its register 0x09: C1 0x07 a read, C2 the chip's
// address, C3 its register (i2c_bus2.v:182-189).
constexpr uint8_t kRegI2cBus2 = 0x3d;
constexpr uint8_t kI2cRead = 0x07;
constexpr uint8_t kN2adrChip = 0x20;
constexpr uint8_t kMcpGpio = 0x09;
constexpr uint32_t kN2adrReadback = (static_cast<uint32_t>(kI2cRead) << 24) | (static_cast<uint32_t>(kN2adrChip) << 16) |
                                    (static_cast<uint32_t>(kMcpGpio) << 8);
constexpr uint8_t kRegTxNco = 0x01;
constexpr uint8_t kRegDrive = 0x09;
constexpr uint8_t kRegTxBuffer = 0x17;
constexpr uint8_t kRegTxLna = 0x0e;
// Register 0x0e as hl2_tx_lna_register() makes it: the gain's code in [13:8] under its enable and direct mode.
constexpr uint32_t kTxLnaOn = (1u << 15) | (1u << 14);
constexpr uint32_t kTxLnaCodeMost = 60;  // +48 dB
// The N2ADR E3 board's power detector as its designer measured it: ADC code, watts (hl2_power_watts()).
struct PowerPoint {
    float code;
    float watts;
};
constexpr PowerPoint kPowerTable[] = {
    {0.0f, 0.0f},          {25.87f, 0.002550f},   {101.02f, 0.012752f},  {265.29f, 0.050601f},
    {647.92f, 0.21646f},   {1196.59f, 0.66548f},  {1603.70f, 1.15572f},  {2012.33f, 1.81189f},
    {2616.77f, 3.00858f},  {3173.82f, 4.39274f},  {3382.79f, 4.97913f},
};
constexpr int kPowerPoints = sizeof kPowerTable / sizeof kPowerTable[0];
constexpr float kSwrMax = 99.9f;

uint16_t be16(const uint8_t* p)
{
    return static_cast<uint16_t>((p[0] << 8) | p[1]);
}

uint32_t be32(const uint8_t* p)
{
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | p[3];
}

void put_be32(uint8_t* p, uint32_t v)
{
    p[0] = static_cast<uint8_t>(v >> 24);
    p[1] = static_cast<uint8_t>(v >> 16);
    p[2] = static_cast<uint8_t>(v >> 8);
    p[3] = static_cast<uint8_t>(v);
}

int32_t be24_signed(const uint8_t* p)
{
    uint32_t v = (static_cast<uint32_t>(p[0]) << 16) | (static_cast<uint32_t>(p[1]) << 8) | p[2];
    if (v & 0x800000u) {
        v |= 0xFF000000u;
    }
    return static_cast<int32_t>(v);
}

// The receive registers: all hl2_encode_control_packet() will write.
bool is_receive_register(const Hl2Register& r)
{
    if (r.address == kRegConfig) {
        return !r.request && (r.value & ~kConfigBits) == 0;
    }
    if (r.address >= kRegNcoFirst && r.address <= kRegNcoLast) {
        return !r.request && r.value <= kMaxNcoHz;
    }
    if (r.address == kRegI2cBus2) {
        return r.request && r.value == kN2adrReadback;  // this one read, and no write to any chip on the bus
    }
    return !r.request && r.address == kRegLna;
}

// What hl2_encode_tx_packet() will write: those, and the transmit registers as this file makes them.
bool is_transmit_register(const Hl2Register& r)
{
    if (r.request) {
        return is_receive_register(r);
    }
    switch (r.address) {
        case kRegTxNco:
            return r.value <= kMaxNcoHz;
        case kRegDrive:
            return (r.value & ~kDriveBits) == kPaOnBit;
        case kRegTxBuffer: {
            const uint32_t latency = r.value & 0x7Fu;
            const uint32_t hang = (r.value >> 8) & 0x1Fu;
            return (r.value & ~0x1F7Fu) == 0 && latency >= 1 && hang >= 1 && hang != HL2_TX_HANG_NEVER;
        }
        case kRegTxLna:
            return (r.value & ~(kTxLnaOn | (0x3Fu << 8))) == 0 && (r.value & kTxLnaOn) == kTxLnaOn &&
                   ((r.value >> 8) & 0x3Fu) <= kTxLnaCodeMost;
        default:
            return is_receive_register(r);
    }
}

void put_be16(uint8_t* p, int16_t v)
{
    p[0] = static_cast<uint8_t>(static_cast<uint16_t>(v) >> 8);
    p[1] = static_cast<uint8_t>(v);
}

// One frame: a register write, and either no samples with MOX (C0[0]) clear, or 63 of them with it set.
void put_frame(uint8_t* frame, const Hl2Register& r, const int16_t* iq)
{
    frame[0] = 0x7F;
    frame[1] = 0x7F;
    frame[2] = 0x7F;
    frame[3] = static_cast<uint8_t>((r.request ? 0x80 : 0) | ((r.address & 0x3F) << 1) | (iq ? 1 : 0));
    put_be32(frame + 4, r.value);
    memset(frame + kFrameHeaderLen, 0, kFrameSampleBytes);  // L and R stay zero: the HL2 has no audio codec
    if (!iq) {
        return;
    }
    for (int k = 0; k < HL2_TX_SAMPLES_PER_PACKET / 2; ++k) {
        uint8_t* sample = frame + kFrameHeaderLen + 8 * k;
        put_be16(sample + 4, iq[2 * k]);
        put_be16(sample + 6, iq[2 * k + 1]);
    }
}

size_t encode_packet(uint32_t sequence, const Hl2Register& first, const Hl2Register& second, const int16_t* iq,
                     uint8_t* out)
{
    out[0] = kMagic0;
    out[1] = kMagic1;
    out[2] = kTypeData;
    out[3] = kEndpointDownstream;
    put_be32(out + 4, sequence);
    put_frame(out + 8, first, iq);
    put_frame(out + 8 + HL2_FRAME_LEN, second, iq ? iq + HL2_TX_SAMPLES_PER_PACKET : nullptr);
    return HL2_PACKET_LEN;
}

size_t encode_start_stop(uint8_t command, uint8_t* out, size_t cap)
{
    if (cap < HL2_START_STOP_LEN) {
        return 0;
    }
    memset(out, 0, HL2_START_STOP_LEN);
    out[0] = kMagic0;
    out[1] = kMagic1;
    out[2] = kTypeStartStop;
    out[3] = command;
    return HL2_START_STOP_LEN;
}

}  // namespace

size_t hl2_encode_discovery_request(uint8_t* out, size_t cap)
{
    if (cap < HL2_DISCOVERY_REQUEST_LEN) {
        return 0;
    }
    memset(out, 0, HL2_DISCOVERY_REQUEST_LEN);
    out[0] = kMagic0;
    out[1] = kMagic1;
    out[2] = kTypeDiscovery;
    return HL2_DISCOVERY_REQUEST_LEN;
}

bool hl2_parse_discovery_reply(const uint8_t* d, size_t len, Hl2DiscoveryReply* out)
{
    if (len != HL2_DISCOVERY_REPLY_LEN || d[0] != kMagic0 || d[1] != kMagic1 || d[10] != HL2_BOARD_ID) {
        return false;
    }
    switch (d[2]) {
        case 0x02:
        case 0x03:
            break;
        default:
            return false;
    }
    out->running = d[2] == 0x03;
    memcpy(out->mac, d + 3, sizeof out->mac);
    out->gateware_major = d[9];
    out->board_id = d[10];
    memcpy(out->static_ip, d + 13, sizeof out->static_ip);
    out->receivers = d[19];
    out->board = d[20] & 0x3F;
    out->gateware_minor = d[21];
    out->response_control = d[27];
    out->temperature_code = be16(d + 28) & 0x0FFF;
    out->forward_code = be16(d + 30) & 0x0FFF;
    out->reverse_code = be16(d + 32) & 0x0FFF;
    out->bias_code = be16(d + 34) & 0x0FFF;
    out->tx_buffer_latency_ms = d[38] & 0x7F;
    out->ptt_hang_ms = d[40] & 0x1F;
    return true;
}

float hl2_temperature_c(uint16_t code)
{
    return (3.26f * code / 4096.0f - 0.5f) / 0.01f;
}

size_t hl2_encode_start(uint8_t* out, size_t cap)
{
    return encode_start_stop(0x01, out, cap);
}

size_t hl2_encode_stop(uint8_t* out, size_t cap)
{
    return encode_start_stop(0x00, out, cap);
}

bool hl2_config_register(Hl2RxRate rate, int receivers, Hl2Register* out, uint8_t n2adr)
{
    if (receivers < 1 || receivers > HL2_MAX_RECEIVERS) {
        return false;
    }
    out->address = kRegConfig;
    out->request = false;
    out->value = (static_cast<uint32_t>(rate) << 24) | (static_cast<uint32_t>(n2adr & 0x7F) << 17) |
                 (static_cast<uint32_t>(receivers - 1) << 3) | (1u << 2);
    return true;
}

uint8_t hl2_n2adr_receive_filters(uint32_t hz)
{
    uint8_t lpf;
    if (hz < 2500000) {
        lpf = 1u << 0;  // 160 m
    } else if (hz < 4500000) {
        lpf = 1u << 1;  // 80 m
    } else if (hz < 8000000) {
        lpf = 1u << 2;  // 60/40 m
    } else if (hz < 15000000) {
        lpf = 1u << 3;  // 30/20 m
    } else if (hz < 22000000) {
        lpf = 1u << 4;  // 17/15 m
    } else {
        lpf = 1u << 5;  // 12/10 m
    }
    return static_cast<uint8_t>(lpf | (hz < 2500000 ? 0u : 1u << 6));  // b6 puts the high-pass in line: not on 160 m
}

uint8_t hl2_n2adr_receive_filters_span(uint32_t low_hz, uint32_t high_hz)
{
    if (low_hz > high_hz) {
        const uint32_t t = low_hz;
        low_hz = high_hz;
        high_hz = t;
    }
    const uint8_t low_pass = hl2_n2adr_receive_filters(high_hz) & 0x3F;
    return static_cast<uint8_t>(low_pass | (hl2_n2adr_receive_filters(low_hz) & 0x40));
}

bool hl2_nco_register(int receiver, uint32_t hz, Hl2Register* out)
{
    if (receiver < 0 || receiver >= HL2_MAX_RECEIVERS || hz > kMaxNcoHz) {
        return false;
    }
    out->address = static_cast<uint8_t>(kRegNcoFirst + receiver);
    out->request = false;
    out->value = hz;
    return true;
}

bool hl2_lna_register(int gain_db, Hl2Register* out)
{
    if (gain_db < -12 || gain_db > 48) {
        return false;
    }
    out->address = kRegLna;
    out->request = false;
    out->value = (1u << 6) | static_cast<uint32_t>(gain_db + 12);
    return true;
}

int hl2_listen_gain_start(const Hl2ListenGain* g, uint8_t filters, int64_t now_us)
{
    for (const auto& k : g->kept) {
        if (k.set && k.filters == filters && now_us - k.at_us <= kHl2ListenGainKeptUs) {
            return k.db;
        }
    }
    return kHl2ListenGainStartDb;
}

void hl2_listen_gain_keep(Hl2ListenGain* g, uint8_t filters, int db, int64_t now_us)
{
    auto* slot = &g->kept[0];
    for (auto& k : g->kept) {
        if (k.set && k.filters == filters) {
            slot = &k;
            break;
        }
        // Else the first unused one, or the one kept longest ago.
        if (slot->set && (!k.set || k.at_us < slot->at_us)) {
            slot = &k;
        }
    }
    slot->filters = filters;
    slot->db = static_cast<int8_t>(db);
    slot->set = true;
    slot->at_us = now_us;
}

int hl2_listen_gain_step(int db, uint32_t clipped, uint32_t words, Hl2GainWindow window)
{
    int less = 0;
    if (clipped * 4 > words) {
        less = 6;
    } else if (window == Hl2GainWindow::Second && clipped * 100 > words) {
        less = 3;
    } else if (window == Hl2GainWindow::Long && clipped >= 4 && static_cast<uint64_t>(clipped) * 1000 > words) {
        less = 3;
    }
    return db - less < kHl2ListenGainFloorDb ? kHl2ListenGainFloorDb : db - less;
}

bool hl2_listen_overloading(uint32_t clipped, uint32_t words)
{
    return clipped * 100 > words;
}

size_t hl2_encode_control_packet(uint32_t sequence, const Hl2Register& first, const Hl2Register& second,
                                 uint8_t* out, size_t cap)
{
    if (cap < HL2_PACKET_LEN || !is_receive_register(first) || !is_receive_register(second)) {
        return 0;
    }
    return encode_packet(sequence, first, second, nullptr, out);
}

bool hl2_tx_nco_register(uint32_t hz, Hl2Register* out)
{
    if (hz > kMaxNcoHz) {
        return false;
    }
    out->address = kRegTxNco;
    out->request = false;
    out->value = hz;
    return true;
}

bool hl2_tx_drive_register(int step, Hl2Register* out)
{
    if (step < 0 || step >= HL2_TX_DRIVE_STEPS) {
        return false;
    }
    out->address = kRegDrive;
    out->request = false;
    out->value = (static_cast<uint32_t>(step) << 28) | kPaOnBit;
    return true;
}

bool hl2_tx_buffer_register(int latency_ms, int hang_ms, Hl2Register* out)
{
    if (latency_ms < 1 || latency_ms > 127 || hang_ms < 1 || hang_ms >= HL2_TX_HANG_NEVER) {
        return false;
    }
    out->address = kRegTxBuffer;
    out->request = false;
    out->value = (static_cast<uint32_t>(hang_ms) << 8) | static_cast<uint32_t>(latency_ms);
    return true;
}

bool hl2_tx_lna_register(int gain_db, Hl2Register* out)
{
    if (gain_db < -12 || gain_db > 48) {
        return false;
    }
    out->address = kRegTxLna;
    out->request = false;
    out->value = kTxLnaOn | (static_cast<uint32_t>(gain_db + 12) << 8);
    return true;
}

uint8_t hl2_n2adr_transmit_filter(uint32_t low_hz, uint32_t high_hz)
{
    struct Filter {
        uint32_t low_hz;
        uint32_t high_hz;
    };
    static const Filter kFilters[] = {
        {1800000, 2000000},    // b0: 160 m
        {3500000, 4000000},    // b1: 80 m
        {5250000, 7300000},    // b2: 60 and 40 m
        {10100000, 14350000},  // b3: 30 and 20 m
        {18068000, 21450000},  // b4: 17 and 15 m
        {24890000, 29700000},  // b5: 12 and 10 m
    };
    if (low_hz > high_hz) {
        return 0;
    }
    for (size_t i = 0; i < sizeof kFilters / sizeof kFilters[0]; ++i) {
        if (low_hz >= kFilters[i].low_hz && high_hz <= kFilters[i].high_hz) {
            return static_cast<uint8_t>(1u << i);
        }
    }
    return 0;
}

uint32_t hl2_n2adr_carrier_low_hz(uint32_t hz, uint32_t wide_hz)
{
    if (hl2_n2adr_transmit_filter(hz, hz + wide_hz) != 0) {
        return hz;
    }
    if (hz > wide_hz && hl2_n2adr_transmit_filter(hz - wide_hz, hz) != 0) {
        return hz - wide_hz;
    }
    return 0;
}

bool hl2_n2adr_may_transmit(uint8_t in_line, uint32_t low_hz, uint32_t high_hz)
{
    const uint8_t built_for = hl2_n2adr_transmit_filter(low_hz, high_hz);
    return built_for != 0 && (in_line & 0x3F) == built_for;
}

size_t hl2_encode_tx_packet(uint32_t sequence, const Hl2Register& first, const Hl2Register& second,
                            const int16_t* iq, uint8_t* out, size_t cap)
{
    if (cap < HL2_PACKET_LEN || !is_transmit_register(first) || !is_transmit_register(second)) {
        return 0;
    }
    return encode_packet(sequence, first, second, iq, out);
}

int hl2_samples_per_frame(int receivers)
{
    if (receivers < 1 || receivers > HL2_MAX_RECEIVERS) {
        return 0;
    }
    return static_cast<int>(kFrameSampleBytes) / (6 * receivers + 2);
}

bool hl2_parse_rx_packet(const uint8_t* d, size_t len, int receivers, Hl2RxPacket* out, int32_t* iq,
                         size_t iq_cap)
{
    const int per_frame = hl2_samples_per_frame(receivers);
    if (per_frame == 0 || len != HL2_PACKET_LEN || d[0] != kMagic0 || d[1] != kMagic1 || d[2] != kTypeData ||
        d[3] != kEndpointUpstream) {
        return false;
    }
    const size_t needed = static_cast<size_t>(2 * receivers * 2 * per_frame);
    if (iq_cap < needed) {
        return false;
    }
    out->sequence = be32(d + 4);
    out->samples = 2 * per_frame;
    const size_t stride = static_cast<size_t>(6 * receivers + 2);
    int32_t* w = iq;
    for (int f = 0; f < 2; ++f) {
        const uint8_t* frame = d + 8 + f * HL2_FRAME_LEN;
        if (frame[0] != 0x7F || frame[1] != 0x7F || frame[2] != 0x7F) {
            return false;
        }
        const uint8_t c0 = frame[3];
        Hl2Status& s = out->status[f];
        s.ptt = c0 & 0x01;
        s.command_response = c0 & 0x80;
        s.address = s.command_response ? static_cast<uint8_t>((c0 >> 1) & 0x3F) : static_cast<uint8_t>((c0 >> 3) & 0x03);
        memcpy(s.data, frame + 4, sizeof s.data);
        for (int k = 0; k < per_frame; ++k) {
            const uint8_t* sample = frame + kFrameHeaderLen + k * stride;
            for (int r = 0; r < receivers; ++r) {
                *w++ = be24_signed(sample + 6 * r);
                *w++ = be24_signed(sample + 6 * r + 3);
            }
        }
    }
    return true;
}

void hl2_n2adr_readback_register(Hl2Register* out)
{
    out->address = kRegI2cBus2;
    out->value = kN2adrReadback;
    out->request = true;
}

Hl2Readback hl2_n2adr_readback_check(const Hl2Status& s, uint8_t n2adr)
{
    if (!s.command_response || s.address != kRegI2cBus2) {
        return Hl2Readback::NotAnAnswer;
    }
    // data[] is C1..C4. A request dropped comes back as it went: 0x07, the chip's address, its register, 0x00.
    if (s.data[0] == kI2cRead && s.data[1] == kN2adrChip && s.data[2] == kMcpGpio && s.data[3] == 0) {
        return Hl2Readback::Dropped;
    }
    const uint8_t want = n2adr & 0x7F;  // GP7 is the receive antenna bit, which we never set (i2c_bus2.v:200)
    const bool outputs = s.data[0] == 0 && s.data[1] == 0;  // polarity, direction
    return outputs && s.data[2] == want && s.data[3] == want ? Hl2Readback::Matches : Hl2Readback::Differs;
}

void hl2_apply_status(const Hl2Status& s, Hl2Telemetry* t)
{
    t->ptt = s.ptt;
    if (s.command_response) {
        return;
    }
    t->seen |= static_cast<uint8_t>(1u << s.address);
    switch (s.address) {
        case 0:
            t->adc_clipped = s.data[0] & 0x01;
            t->tx_inhibited = !(s.data[0] & 0x02);
            t->tx_fifo_recovery = s.data[2] & 0x80;
            t->tx_fifo_count = s.data[2] & 0x7F;
            t->gateware_major = s.data[3];
            break;
        case 1: {
            // A temperature word of 0 is no reading, and the last one stands: the HL2 sends one in the first
            // packets after it is keyed (bench, 2026-12-15, gateware 74.2), and 0 would read as -50 C.
            const uint16_t temperature = be16(s.data) & 0x0FFF;
            if (temperature != 0) {
                t->temperature_code = temperature;
            }
            t->forward_code = be16(s.data + 2) & 0x0FFF;
            break;
        }
        case 2:
            t->reverse_code = be16(s.data) & 0x0FFF;
            t->bias_code = be16(s.data + 2) & 0x0FFF;
            break;
        default:  // address 3 carries a debug word, unused on an HL2 (control.v:475)
            break;
    }
}

int hl2_tx_fifo_samples(const Hl2Telemetry& t)
{
    return t.tx_fifo_count * 32;
}

float hl2_power_watts(float code)
{
    if (!(code > 0.0f)) {
        return 0.0f;
    }
    const PowerPoint& top = kPowerTable[kPowerPoints - 1];
    if (code >= top.code) {
        const float ratio = code / top.code;
        return top.watts * ratio * ratio;
    }
    int hi = 1;
    while (kPowerTable[hi].code < code) {
        ++hi;
    }
    const PowerPoint& a = kPowerTable[hi - 1];
    const PowerPoint& b = kPowerTable[hi];
    const float va = sqrtf(a.watts), vb = sqrtf(b.watts);
    const float volts = va + (vb - va) * (code - a.code) / (b.code - a.code);
    return volts * volts;
}

float hl2_swr(float code_a, float code_b)
{
    const float watts_a = hl2_power_watts(code_a), watts_b = hl2_power_watts(code_b);
    const float forward = watts_a > watts_b ? watts_a : watts_b;
    const float reverse = watts_a > watts_b ? watts_b : watts_a;
    if (forward <= 0.0f) {
        return kSwrMax;
    }
    const float gamma = sqrtf(reverse / forward);
    if (gamma >= 1.0f) {
        return kSwrMax;
    }
    return fminf((1.0f + gamma) / (1.0f - gamma), kSwrMax);
}

float hl2_pa_current_a(float code)
{
    return code > 0.0f ? 3.26f * code / 4096.0f / 50.0f / 0.04f * 1.27f : 0.0f;
}

uint32_t hl2_sequence_note(Hl2SequenceTracker* t, uint32_t sequence)
{
    sequence &= kHl2SequenceMask;
    if (!t->started) {
        t->started = true;
        t->expected = (sequence + 1) & kHl2SequenceMask;
        return 0;
    }
    const uint32_t ahead = (sequence - t->expected) & kHl2SequenceMask;  // wraps at 2^20
    if (ahead > kHl2SequenceMask / 2) {                                 // behind the expected number
        ++t->out_of_order;
        return 0;
    }
    t->expected = (sequence + 1) & kHl2SequenceMask;
    if (ahead == 0) {
        return 0;
    }
    ++t->gaps;
    t->lost += ahead;
    return ahead;
}

void hl2_link_local_ipv4(const uint8_t mac[6], bool avoid_reserved, uint8_t out[4])
{
    out[0] = 169;
    out[1] = 254;
    out[2] = mac[4];
    out[3] = mac[5];
    if (avoid_reserved) {
        switch (out[2]) {
            case 0:
                out[2] = 1;
                break;
            case 255:
                out[2] = 254;
                break;
            default:
                break;
        }
    }
}
