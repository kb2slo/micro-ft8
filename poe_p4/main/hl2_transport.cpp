// The HL2 over the P4's Ethernet port (hl2_transport.h; docs/architecture/hl2.md).
//
// Board-only: the EMAC, the IP101 PHY, lwIP and one UDP socket. Everything sent and parsed goes through
// components/hl2_proto. In a build without CONFIG_HL2_TRANSMIT every data packet goes
// through hl2_encode_control_packet(), which cannot encode MOX or any transmit register, so nothing here can key
// the radio. With it, each packet is hl2_encode_tx_packet()'s, keyed when the transmit session says so
// (hl2_radio.h, components/hl2_tx): not yet proven on a radio.
//
// Addresses (docs/roadmap/hl2-support.md, Decided): ours is static link-local, derived from our MAC as the HL2 derives its own,
// so the segment needs no DHCP server and no conflict probe. Finding the HL2 never assumes 169.254/16 beyond the
// broadcast it is sent to: whatever address answers discovery is the one streamed from.
//
// Pacing: one downstream control packet for every upstream packet, so the HL2's watchdog is fed exactly while we
// are receiving, and the stream stops on its own if this task does.

#include <atomic>
#include <cstdio>
#include <cstring>

#include "esp_attr.h"
#include "esp_eth.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "esp_netif_net_stack.h"
#include "lwip/etharp.h"
#include "lwip/priv/tcpip_priv.h"
#include "lwip/sockets.h"

#include "debug_log.h"
#include "dial_history.h"
#include "hl2_proto.h"
#include "hl2_rx_frontend.h"
#include "iq_frontend.h"
#include "listen_dsp.h"
#include "porta.h"
#include "porta_proto.h"
#include "rtc_core.h"

#include "hl2_radio.h"
#include "hl2_transport.h"
#include "hl2_filter_seq.h"
#include "hl2_tx.h"
#include "porta_host.h"

static const char* TAG = "HL2";

// The U213's IP101 (docs/architecture/main_board.md): ESP-IDF's ESP32-P4 RMII defaults, plus these.
constexpr int kPhyAddress = 1;
constexpr int kPhyResetGpio = 51;

constexpr int kRecvTimeoutMs = 100;
constexpr int64_t kStreamLostUs = 1000 * 1000;
constexpr int64_t kStatusEveryUs = 15 * 1000 * 1000;
constexpr int kDiscoveryEveryMs = 1000;
// The LNA starts at the HL2's own power-on gain and steps down while the ADC clips, never back up within a stream:
// with an antenna on and no filter chosen the ADC clipped on every status word (bench, 2026-11-03).
constexpr int kLnaStartDb = 20;
constexpr int kLnaFloorDb = -12;
constexpr int kLnaStepDb = 3;
constexpr int64_t kLnaCheckUs = 1000 * 1000;
// While keyed, and this long after, RF may still be up: the HL2 plays what it was sent for its buffer's latency,
// ramps, and holds PTT for the hang (hl2_tx.h: 40 ms and 12 ms), and a relay takes a few more to let go. The
// receiver hears our own transmitter, at its least gain while the HL2 is keyed (hl2_tx.h, kHl2TxReceiveGainDb),
// so a clipped ADC then is no reason to take gain off receive's own setting, which never comes back within a
// stream; and a dial change waits, so no filter relay moves under RF.
constexpr int64_t kTxRfHoldUs = 200 * 1000;
constexpr EventBits_t kLinkUp = BIT0;
constexpr EventBits_t kActive = BIT1;  // the HL2 is the radio feeding channel 0

static EventGroupHandle_t s_events;
static uint8_t s_our_ip[4];
static esp_netif_t* s_netif;
static uint32_t s_known_hl2 = 0;  // the HL2's address once found this boot, network order; 0 until then

// What the transport knows of the HL2, for the app's radio chip and slot bar (hl2_transport_state_name()).
enum class Hl2State : int { Off, NoLink, Silent, Busy, Found, Streaming, Lost, Listening };
static std::atomic<int> s_state{static_cast<int>(Hl2State::Off)};
static std::atomic<uint16_t> s_temperature_code{0};  // the stream's last temperature reading; 0 with none
static std::atomic<int64_t> s_overload_until_us{0};  // the ADC clipped with the LNA at its floor until then

// Ethernet could not start: a half-started EMAC is not installed twice, so the HL2 stays off until the P4
// restarts. Set by the HL2 task, which starts Ethernet, and read by the main loop.
static std::atomic<bool> s_failed{false};
static std::atomic<int> s_gateware{-1};  // major << 8 | minor, from the last discovery reply; -1 for none
static std::atomic<uint64_t> s_mac{0};   // the MAC in the last discovery reply, its six bytes high to low; 0 for none

static void set_state(Hl2State st)
{
    s_state.store(static_cast<int>(st));
}

// ARP, run in lwIP's thread: clear this interface's cache, or ask whether an address has a resolved entry. A
// silent HL2 still answers ARP, so a fresh entry after a probe means it is there and only not answering discovery.
struct ArpCall {
    struct tcpip_api_call_data base;
    ip4_addr_t ip;
    bool clear;
    bool found;
};

static err_t arp_in_lwip(struct tcpip_api_call_data* call)
{
    ArpCall* a = reinterpret_cast<ArpCall*>(call);
    struct netif* n = static_cast<struct netif*>(esp_netif_get_netif_impl(s_netif));
    if (!n) {
        return ERR_IF;
    }
    if (a->clear) {
        etharp_cleanup_netif(n);
    } else {
        struct eth_addr* eth = nullptr;
        const ip4_addr_t* ip = nullptr;
        a->found = etharp_find_addr(n, &a->ip, &eth, &ip) >= 0;
    }
    return ERR_OK;
}

static bool arp_call(uint32_t addr, bool clear)
{
    ArpCall a = {};
    a.ip.addr = addr;
    a.clear = clear;
    return tcpip_api_call(arp_in_lwip, &a.base) == ERR_OK && a.found;
}

// One packet each way, and one packet's I/Q: static, so the task's stack stays small, and in PSRAM, since lwIP
// copies to and from them and no DMA touches them (docs/architecture/memory.md).
static EXT_RAM_BSS_ATTR uint8_t s_rx[HL2_PACKET_LEN + 16];
static EXT_RAM_BSS_ATTR uint8_t s_tx[HL2_PACKET_LEN];
// One packet's samples, every receiver's: two frames of N receivers, I and Q, 63 samples a frame for one receiver,
// 36 for two and 25 for three (hl2_samples_per_frame()).
constexpr int kMaxReceivers = kHl2RxReceivers;
constexpr int kPacketValuesMax = 2 * 3 * 2 * 25;
static_assert(kMaxReceivers == 3 && kPacketValuesMax >= 2 * 2 * 2 * 36 && kPacketValuesMax >= 2 * 2 * 63,
              "sized for one receiver's packet, two's and three's");
static EXT_RAM_BSS_ATTR int32_t s_iq[kPacketValuesMax];
static EXT_RAM_BSS_ATTR int16_t s_tx_iq[2 * HL2_TX_SAMPLES_PER_PACKET];  // a keyed packet's samples

// ---- Samples to decode -----------------------------------------------------------------------------------------
//
// The HL2 task writes each packet's I/Q, as float frames (I, Q, full scale ±1), into a stream buffer; the decode
// pipeline's ingest task reads them through the front end (hl2_audio_read_ft8_samples). One writer, one reader.
// Only whole packets are written, so the buffer always holds whole frames, and a packet with no room is dropped and
// counted. A sequence gap is written as that many packets of zeros (docs/roadmap/hl2-support.md, Receive), so the slot's timeline holds.
// Half a second of stream, in PSRAM; so is the front end, since internal RAM is the budget (memory.md).
// With more than one receiver a frame holds each receiver's I and Q in turn, as the packet does, so every
// receiver's samples stay in step; the reader takes them apart (hl2_audio_read_ft8_samples()).
constexpr int kFramesPerPacketMax = 2 * 63;  // one receiver's; two receivers send 72 frames a packet, three 50
constexpr size_t kFrameBytesMax = kMaxReceivers * 2 * sizeof(float);
constexpr size_t kRingBytes = 24000 * kFrameBytesMax;
static EXT_RAM_BSS_ATTR uint8_t s_ring_storage[kRingBytes + 1];
static StaticStreamBuffer_t s_ring_struct;
static StreamBufferHandle_t s_ring;
static EXT_RAM_BSS_ATTR float s_frames[kPacketValuesMax];        // the HL2 task's packet, as floats
static EXT_RAM_BSS_ATTR float s_zero_frames[kPacketValuesMax];   // a lost packet
// One front end per channel placed, each on its receiver's I/Q (hl2_rx_frontend.h; docs/architecture/hl2.md,
// Receive).
static EXT_RAM_BSS_ATTR iq_frontend_t s_frontends[RX_MAX_CHANNELS];
constexpr int kReadFrames = 8 * kFramesPerPacketMax;
static EXT_RAM_BSS_ATTR float s_read_frames[kMaxReceivers * 2 * kReadFrames];  // the reader's chunk, every receiver's
static EXT_RAM_BSS_ATTR float s_one_frames[2 * kReadFrames];                   // one receiver's of it
static std::atomic<bool> s_streaming{false};   // samples are arriving; the reader may run
static std::atomic<uint32_t> s_stream_gen{0};  // bumped at each stream start, so the reader resets the front end
static uint32_t s_reader_gen = 0;              // ingest task only
// The placement the pipeline's run asks for (hl2_audio_set_placement()): each channel's receiver and its centre
// from that receiver's NCO; receiver 0's NCO against the dial, which the HL2 task tunes to as the dial moves; and
// the other receivers' NCOs, which are where the placement put them.
static std::atomic<int> s_receiver_of[RX_MAX_CHANNELS];
static std::atomic<int32_t> s_center_hz[RX_MAX_CHANNELS];
static std::atomic<int> s_placed{0};
static std::atomic<int32_t> s_nco_shift_hz{0};
static std::atomic<int> s_want_receivers{1};
static std::atomic<uint32_t> s_want_nco_hz[kMaxReceivers];  // receivers past 0
static std::atomic<int> s_stream_receivers{0};       // the receivers of the stream in the ring; 0 with no stream
// A transmission's low-pass, asked for by the radio's side (hl2_transport_tx_filter()) and taken by the stream.
static std::atomic<bool> s_tx_filter_asked{false};
static std::atomic<uint8_t> s_tx_filter{0};
static std::atomic<int64_t> s_tx_filter_by_us{0};
static std::atomic<bool> s_filter_idle{true};  // the stream's low-pass sequence is Idle (hl2_transport_filter_idle())
static std::atomic<uint32_t> s_channels_request{0};  // bumped by each run
static uint32_t s_reader_request = UINT32_MAX;       // ingest task only: the request the front ends are set up for
static int s_ready = 0;                              // ingest task only: front ends set up, the first that many
static std::atomic<uint32_t> s_frontend_us{0};
static std::atomic<uint32_t> s_ring_drops{0};  // packets with no room in the ring
static std::atomic<uint32_t> s_dial_hz{0};     // the station's dial: the receiver's NCO
static std::atomic<uint32_t> s_applied_dial_hz{0};  // the dial the stream's NCO and filters are set for now


static void ring_write_packet(const float* frames, int values)
{
    const size_t bytes = static_cast<size_t>(values) * sizeof(float);
    if (xStreamBufferSpacesAvailable(s_ring) < bytes ||
        xStreamBufferSend(s_ring, frames, bytes, 0) != bytes) {
        s_ring_drops.fetch_add(1, std::memory_order_relaxed);
    }
}

// ---- Listen (docs/architecture/listen.md) ------------------------------------------------------------------------
//
// Hearing a band instead of decoding it: one receiver, as wide as asked for, whose I/Q goes through the same ring
// to a task of its own, which makes waterfall rows and one sideband's audio (components/listen_dsp) and sends
// them to the sidekick. It is a stream of its own (listen_stream()), sent with receive's packets alone: FT8's
// stream ends for it and comes back after, and nothing in it can key the radio.
//
// What is wanted is written by the main loop and read by the HL2's task and Listen's, under a spinlock held for
// the copy alone, with a count of its changes. It was a sequence lock whose readers spun while a write was
// under way: the HL2's task outranks the main loop on the same core, so a read that began inside a write spun
// for ever with the writer never run again, and the main board hung (bench, 2026-12-22, seconds into the first
// swipe of the dial, which writes eight times a second).
static std::atomic<bool> s_listen_on{false};
static std::atomic<uint32_t> s_listen_seq{0};  // bumped by each change of s_listen_want, inside s_listen_lock
static portMUX_TYPE s_listen_lock = portMUX_INITIALIZER_UNLOCKED;
static porta_listen_t s_listen_want;
static std::atomic<bool> s_listening{false};      // Listen's stream is in the ring
static std::atomic<uint32_t> s_listen_gen{0};     // bumped at each such stream's start
static std::atomic<int> s_listen_lna_db{0};
static std::atomic<uint32_t> s_listen_lost{0};
static std::atomic<int64_t> s_listen_clipped_us{0};  // when the ADC last clipped in Listen's stream
static TaskHandle_t s_listen_task = nullptr;

static uint32_t listen_wanted(porta_listen_t* out)
{
    portENTER_CRITICAL(&s_listen_lock);
    *out = s_listen_want;
    const uint32_t seq = s_listen_seq.load();
    portEXIT_CRITICAL(&s_listen_lock);
    return seq;
}

constexpr int kListenReadFrames = 8 * kFramesPerPacketMax;
constexpr int kListenRowBins = 1024;
constexpr uint32_t kListenRowsPerSecond = 5;
static EXT_RAM_BSS_ATTR listen_spectrum_t s_listen_spectrum;
static EXT_RAM_BSS_ATTR listen_audio_t s_listen_audio;
static EXT_RAM_BSS_ATTR float s_listen_frames[2 * kListenReadFrames];

static int32_t listen_offset_hz(uint32_t hz, uint32_t center_hz)
{
    const int64_t d = static_cast<int64_t>(hz) - static_cast<int64_t>(center_hz);
    return d > INT32_MAX ? INT32_MAX : d < INT32_MIN ? INT32_MIN : static_cast<int32_t>(d);
}

// Listen's own task, on the core decode has (it has nothing to decode meanwhile): the ring's I/Q into rows and
// audio. It is the ring's one reader while Listen's stream is in it.
static void listen_task(void* /*arg*/)
{
    static uint8_t row[kListenRowBins];
    static uint8_t ulaw[256];
    static uint8_t audio_out[PORTA_LISTEN_AUDIO_BYTES_MAX];
    while (true) {
        if (!s_listening.load()) {
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(200));
            continue;
        }
        const uint32_t stream_gen = s_listen_gen.load();
        porta_listen_t want{};
        uint32_t seq = listen_wanted(&want);
        const uint32_t rate_hz = porta_listen_rate_hz(want.rate);
        const uint8_t stream_rate = want.rate;
        listen_spectrum_init(&s_listen_spectrum, rate_hz, kHl2RxFrontendConfig.negate_q, kListenRowsPerSecond);
        bool audio = false, audio_stale = true;
        uint8_t gen = static_cast<uint8_t>(esp_timer_get_time() >> 10);  // unlike the last stream's
        uint16_t row_number = 0;
        uint32_t audio_sent = 0;
        size_t audio_held = 0;
        int64_t next_status = 0;
        uint32_t work_us = 0;
        int64_t work_since = esp_timer_get_time();
        const auto send_status = [&] {
            porta_listen_status_t st{};
            st.gen = gen;
            st.now = want;
            st.now.rate = stream_rate;
            st.bins = kListenRowBins;
            st.floor_db = static_cast<int16_t>(LISTEN_ROW_FLOOR_DB);
            const float level = audio ? listen_audio_level_db(&s_listen_audio) : -200.0f;
            st.level_db = static_cast<int8_t>(level < -128.0f ? -128.0f : level > 0.0f ? 0.0f : level);
            st.lna_db = static_cast<int8_t>(s_listen_lna_db.load());
            st.flags = static_cast<uint8_t>((audio ? PORTA_LISTEN_FLAG_AUDIO : 0) |
                                            (esp_timer_get_time() - s_listen_clipped_us.load() < 1500 * 1000
                                                 ? PORTA_LISTEN_FLAG_OVERLOAD
                                                 : 0));
            const uint32_t lost = s_listen_lost.load();
            st.lost = static_cast<uint16_t>(lost > 0xFFFFu ? 0xFFFFu : lost);
            porta_emit_listen_status(&st);
            next_status = esp_timer_get_time() + 1000 * 1000;
        };
        while (s_listening.load() && s_listen_gen.load() == stream_gen) {
            const size_t got = xStreamBufferReceive(s_ring, s_listen_frames, sizeof s_listen_frames, pdMS_TO_TICKS(100));
            const size_t frames = got / (2 * sizeof(float));
            const int64_t began = esp_timer_get_time();
            if (s_listen_seq.load() != seq) {
                porta_listen_t now{};
                seq = listen_wanted(&now);
                audio_stale = audio_stale || now.carrier_hz != want.carrier_hz || now.lower != want.lower ||
                              now.center_hz != want.center_hz;
                const bool view_moved = now.center_hz != want.center_hz || now.view_lo_hz != want.view_lo_hz ||
                                        now.view_hi_hz != want.view_hi_hz;
                want = now;  // a new rate is a new stream: the HL2's task ends this one
                if (view_moved) {
                    ++gen;
                    // A block gathered across a retune is of neither place.
                    listen_spectrum_release(&s_listen_spectrum);
                }
                next_status = 0;
            }
            if (audio_stale) {
                audio_stale = false;
                // The same sideband somewhere else is a dial being turned: the audio's level carries over.
                const int32_t carrier = listen_offset_hz(want.carrier_hz, want.center_hz);
                if (audio && want.carrier_hz != 0 && s_listen_audio.lower == (want.lower != 0)) {
                    audio = listen_audio_retune(&s_listen_audio, carrier) ||
                            listen_audio_init(&s_listen_audio, rate_hz, kHl2RxFrontendConfig.negate_q, carrier, want.lower != 0);
                } else {
                    audio = want.carrier_hz != 0 &&
                            listen_audio_init(&s_listen_audio, rate_hz, kHl2RxFrontendConfig.negate_q, carrier, want.lower != 0);
                }
                next_status = 0;
            }
            if (began >= next_status) {
                send_status();
            }
            if (frames == 0) {
                continue;
            }
            if (listen_spectrum_feed(&s_listen_spectrum, s_listen_frames, frames)) {
                if (listen_spectrum_row(&s_listen_spectrum, listen_offset_hz(want.view_lo_hz, want.center_hz),
                                        listen_offset_hz(want.view_hi_hz, want.center_hz), row, kListenRowBins)) {
                    for (int at = 0; at < kListenRowBins; at += PORTA_LISTEN_ROW_BYTES_MAX) {
                        const int n = kListenRowBins - at < static_cast<int>(PORTA_LISTEN_ROW_BYTES_MAX)
                                          ? kListenRowBins - at
                                          : static_cast<int>(PORTA_LISTEN_ROW_BYTES_MAX);
                        porta_emit_listen_row(gen, row_number, static_cast<uint16_t>(at), row + at, static_cast<size_t>(n));
                    }
                    ++row_number;
                }
                listen_spectrum_release(&s_listen_spectrum);
            }
            if (audio) {
                const int n = listen_audio_process(&s_listen_audio, s_listen_frames, frames, ulaw, sizeof ulaw);
                for (int i = 0; i < n; ++i) {
                    audio_out[audio_held++] = ulaw[i];
                    if (audio_held == sizeof audio_out) {
                        porta_emit_listen_audio(audio_sent, audio_out, audio_held);
                        audio_sent += static_cast<uint32_t>(audio_held);
                        audio_held = 0;
                    }
                }
            }
            const int64_t ended = esp_timer_get_time();
            work_us += static_cast<uint32_t>(ended - began);
            if (ended - work_since >= kStatusEveryUs) {
                ESP_LOGI(TAG, "listen: %lu ms of DSP in %lu ms, %u rows, %lu audio samples, ring %u bytes waiting",
                         (unsigned long)(work_us / 1000), (unsigned long)((ended - work_since) / 1000),
                         (unsigned)row_number, (unsigned long)audio_sent,
                         (unsigned)xStreamBufferBytesAvailable(s_ring));
                work_us = 0;
                work_since = ended;
            }
        }
    }
}

static void on_eth_event(void* /*arg*/, esp_event_base_t /*base*/, int32_t id, void* data)
{
    switch (id) {
        case ETHERNET_EVENT_CONNECTED: {
            xEventGroupSetBits(s_events, kLinkUp);
            // The IP101 is 10/100: a half-duplex link would show only as gaps under load, so say what it got.
            eth_speed_t speed = ETH_SPEED_10M;
            eth_duplex_t duplex = ETH_DUPLEX_HALF;
            esp_eth_handle_t eth = data ? *static_cast<esp_eth_handle_t*>(data) : nullptr;
            if (eth) {
                esp_eth_ioctl(eth, ETH_CMD_G_SPEED, &speed);
                esp_eth_ioctl(eth, ETH_CMD_G_DUPLEX_MODE, &duplex);
            }
            ESP_LOGI(TAG, "link up, %s Mb/s %s duplex", speed == ETH_SPEED_100M ? "100" : "10",
                     duplex == ETH_DUPLEX_FULL ? "full" : "half");
            if (duplex != ETH_DUPLEX_FULL) {
                debug_log_line("HL2 Ethernet link is half duplex: expect gaps");
            }
            if (s_state.load() != static_cast<int>(Hl2State::Off) && s_state.load() != static_cast<int>(Hl2State::Lost)) {
                set_state(Hl2State::Silent);
            }
            break;
        }
        case ETHERNET_EVENT_DISCONNECTED:
            xEventGroupClearBits(s_events, kLinkUp);
            ESP_LOGW(TAG, "link down");
            debug_log_line("HL2 Ethernet link down");
            if (s_state.load() != static_cast<int>(Hl2State::Off)) {
                set_state(Hl2State::NoLink);
            }
            break;
        default:
            break;
    }
}

static bool start_ethernet(void)
{
    esp_err_t err = esp_netif_init();
    if (err == ESP_OK) {
        err = esp_event_loop_create_default();
        if (err == ESP_ERR_INVALID_STATE) {
            err = ESP_OK;  // already made by someone else
        }
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "netif or event loop: %s", esp_err_to_name(err));
        return false;
    }

    eth_mac_config_t mac_config = ETH_MAC_DEFAULT_CONFIG();
    eth_esp32_emac_config_t emac_config = ETH_ESP32_EMAC_DEFAULT_CONFIG();
    eth_phy_config_t phy_config = ETH_PHY_DEFAULT_CONFIG();
    phy_config.phy_addr = kPhyAddress;
    phy_config.reset_gpio_num = kPhyResetGpio;
    esp_eth_mac_t* mac = esp_eth_mac_new_esp32(&emac_config, &mac_config);
    esp_eth_phy_t* phy = esp_eth_phy_new_ip101(&phy_config);
    esp_eth_config_t config = ETH_DEFAULT_CONFIG(mac, phy);
    esp_eth_handle_t eth = nullptr;
    if (!mac || !phy || (err = esp_eth_driver_install(&config, &eth)) != ESP_OK) {
        ESP_LOGE(TAG, "Ethernet driver: %s", mac && phy ? esp_err_to_name(err) : "MAC or PHY not created");
        return false;
    }

    esp_netif_config_t netif_config = ESP_NETIF_DEFAULT_ETH();
    esp_netif_t* netif = esp_netif_new(&netif_config);
    s_netif = netif;
    if (!netif || esp_netif_attach(netif, esp_eth_new_netif_glue(eth)) != ESP_OK) {
        ESP_LOGE(TAG, "netif attach failed");
        return false;
    }

    uint8_t our_mac[6];
    esp_read_mac(our_mac, ESP_MAC_ETH);
    hl2_link_local_ipv4(our_mac, true, s_our_ip);
    esp_netif_dhcpc_stop(netif);
    esp_netif_ip_info_t info = {};
    IP4_ADDR(&info.ip, s_our_ip[0], s_our_ip[1], s_our_ip[2], s_our_ip[3]);
    IP4_ADDR(&info.netmask, 255, 255, 0, 0);
    if ((err = esp_netif_set_ip_info(netif, &info)) != ESP_OK) {
        ESP_LOGE(TAG, "static link-local address: %s", esp_err_to_name(err));
        return false;
    }

    esp_event_handler_register(ETH_EVENT, ESP_EVENT_ANY_ID, on_eth_event, nullptr);
    if ((err = esp_eth_start(eth)) != ESP_OK) {
        ESP_LOGE(TAG, "esp_eth_start: %s", esp_err_to_name(err));
        return false;
    }
    ESP_LOGI(TAG, "Ethernet started, our address %u.%u.%u.%u", s_our_ip[0], s_our_ip[1], s_our_ip[2],
             s_our_ip[3]);
    return true;
}

static void send_to(int sock, const sockaddr_in& to, const uint8_t* data, size_t len)
{
    sendto(sock, data, len, 0, reinterpret_cast<const sockaddr*>(&to), sizeof to);
}

// Broadcasts discovery until a stopped HL2 answers; fills its address. False if the link dropped meanwhile.
static bool discover(int sock, sockaddr_in* hl2, Hl2DiscoveryReply* reply)
{
    sockaddr_in broadcast = {};
    broadcast.sin_family = AF_INET;
    broadcast.sin_port = htons(HL2_PORT);
    broadcast.sin_addr.s_addr = htonl(0xA9FEFFFFu);  // 169.254.255.255
    uint8_t request[HL2_DISCOVERY_REQUEST_LEN];
    hl2_encode_discovery_request(request, sizeof request);
    bool said_running = false;
    while ((xEventGroupGetBits(s_events) & (kLinkUp | kActive)) == (kLinkUp | kActive)) {
        bool running_reply = false;
        if (s_known_hl2) {
            // Probe where it was: a fresh ARP entry after this send means it is there, if silent.
            arp_call(s_known_hl2, true);
            sockaddr_in known = broadcast;
            known.sin_addr.s_addr = s_known_hl2;
            send_to(sock, known, request, sizeof request);
        }
        send_to(sock, broadcast, request, sizeof request);
        const int64_t until = esp_timer_get_time() + kDiscoveryEveryMs * 1000;
        while (esp_timer_get_time() < until) {
            sockaddr_in from = {};
            socklen_t from_len = sizeof from;
            const int n = recvfrom(sock, s_rx, sizeof s_rx, 0, reinterpret_cast<sockaddr*>(&from), &from_len);
            if (n <= 0 || !hl2_parse_discovery_reply(s_rx, static_cast<size_t>(n), reply)) {
                continue;
            }
            if (reply->running) {
                // Another client holds the stream; taking it would be a stream loss for them (docs/roadmap/hl2-support.md, Safety 11).
                running_reply = true;
                set_state(Hl2State::Busy);
                if (!said_running) {
                    ESP_LOGW(TAG, "an HL2 answered but is already streaming to another client; waiting");
                    said_running = true;
                }
                continue;
            }
            *hl2 = from;
            hl2->sin_port = htons(HL2_PORT);
            s_known_hl2 = from.sin_addr.s_addr;
            set_state(Hl2State::Found);
            return true;
        }
        if (!running_reply) {
            if (s_known_hl2 && arp_call(s_known_hl2, false)) {
                set_state(Hl2State::Busy);  // answers ARP, not discovery: streaming to someone else
            } else if (s_state.load() != static_cast<int>(Hl2State::Lost)) {
                set_state(Hl2State::Silent);
            }
        }
    }
    return false;
}

static void log_status(const Hl2SequenceTracker& seq, uint32_t packets, uint32_t clipped,
                       const Hl2Telemetry& tel)
{
    char line[192];
    const uint32_t drops = s_ring_drops.load(std::memory_order_relaxed);
    snprintf(line, sizeof line,
             "HL2 rx packets %lu gaps %lu lost %lu late %lu ring_drops %lu clipped %lu temp %.1f C",
             (unsigned long)packets, (unsigned long)seq.gaps, (unsigned long)seq.lost,
             (unsigned long)seq.out_of_order, (unsigned long)drops, (unsigned long)clipped,
             (tel.seen & 0x02) ? hl2_temperature_c(tel.temperature_code) : 0.0f);
    ESP_LOGI(TAG, "%s", line);
    if (seq.gaps || clipped || drops) {
        debug_log_line(line);
    }
}

// Starts the receivers the placement uses and runs until the stream stops arriving, or the placement wants another
// number of them. Returns after sending stop.
// The NCOs of the receivers past the first, as the console lines read them after the first's: " and 14074000",
// or ", 14074000 and 28074000". alone is for a line that names no first: " 14074000", " 14074000 and 28074000".
struct MoreNcosText {
    char text[16 * kMaxReceivers];
};
static MoreNcosText more_ncos_text(const uint32_t* more_hz, int receivers, bool alone = false)
{
    MoreNcosText out{};
    size_t used = 0;
    for (int r = 1; r < receivers && used < sizeof out.text; ++r) {
        const char* lead = (alone && r == 1) ? " " : r == receivers - 1 ? " and " : ", ";
        const int n = snprintf(out.text + used, sizeof out.text - used, "%s%lu", lead, (unsigned long)more_hz[r]);
        if (n < 0) break;
        used += static_cast<size_t>(n);
    }
    return out;
}

static void stream(int sock, const sockaddr_in& hl2)
{
    Hl2Register config{}, nco{}, lna{};
    uint32_t dial = s_dial_hz.load();
    int32_t shift = s_nco_shift_hz.load();  // the NCO against the dial: off it while FT4 beside FT8 needs it
    int receivers = s_want_receivers.load();
    if (receivers < 1 || receivers > kMaxReceivers) {
        receivers = 1;
    }
    const int packet_values = 2 * receivers * 2 * hl2_samples_per_frame(receivers);
    // The receivers past the first, each where the placement put it; and the filters for all of them at once:
    // the low-pass for the highest, the high-pass only while the lowest is above it.
    Hl2Register nco_more[kMaxReceivers] = {};
    uint32_t more_hz[kMaxReceivers] = {};
    const auto set_filters = [&] {
        uint32_t low = dial, high = dial;
        for (int r = 1; r < receivers; ++r) {
            low = more_hz[r] < low ? more_hz[r] : low;
            high = more_hz[r] > high ? more_hz[r] : high;
        }
        hl2_config_register(Hl2RxRate::Rate48k, receivers, &config, hl2_n2adr_receive_filters_span(low, high));
    };
    for (int r = 1; r < receivers; ++r) {
        more_hz[r] = s_want_nco_hz[r].load();
        if (!hl2_nco_register(r, more_hz[r], &nco_more[r])) {
            ESP_LOGE(TAG, "receiver %d's %lu Hz is outside the HL2's range; not streaming", r, (unsigned long)more_hz[r]);
            vTaskDelay(pdMS_TO_TICKS(1000));
            return;
        }
    }
    set_filters();
    int lna_db = kLnaStartDb;
    hl2_lna_register(lna_db, &lna);
    if (!hl2_nco_register(0, static_cast<uint32_t>(static_cast<int64_t>(dial) + shift), &nco)) {
        ESP_LOGE(TAG, "dial %lu Hz is outside the HL2's range; not streaming", (unsigned long)dial);
        vTaskDelay(pdMS_TO_TICKS(1000));
        return;
    }
    uint32_t tx_seq = 0;
    // Receive's packet: one receiver's NCO and, in turn, the config (filters) and the LNA; each receiver's NCO
    // for two packets running, so the config and the LNA go out beside every one. No MOX, no transmit register.
    const auto send_receive_packet = [&] {
        const int which = static_cast<int>((tx_seq / 2) % static_cast<uint32_t>(receivers));
        if (hl2_encode_control_packet(tx_seq, (tx_seq & 1) ? lna : config, which == 0 ? nco : nco_more[which], s_tx,
                                      sizeof s_tx)) {
            send_to(sock, hl2, s_tx, sizeof s_tx);
        }
        ++tx_seq;
    };
    for (int i = 0; i < 4 * receivers; ++i) {
        send_receive_packet();
    }
    uint8_t start[HL2_START_STOP_LEN];
    hl2_encode_start(start, sizeof start);
    send_to(sock, hl2, start, sizeof start);
    if (receivers == 1) {
        ESP_LOGI(TAG, "streaming one receiver at 48 kHz, NCO %lu Hz, N2ADR filters 0x%02x, LNA %+d dB",
                 (unsigned long)nco.value, (unsigned)((config.value >> 17) & 0x7F), lna_db);
    } else {
        ESP_LOGI(TAG, "streaming %d receivers at 48 kHz, NCOs %lu%s Hz, N2ADR filters 0x%02x, LNA %+d dB",
                 receivers, (unsigned long)nco.value, more_ncos_text(more_hz, receivers).text,
                 (unsigned)((config.value >> 17) & 0x7F), lna_db);
    }
    debug_log_line("HL2 streaming");
    // Transmit runs whatever the receivers: its packets carry every receiver's NCO in turn, and a transmission
    // keys only once the low-pass built for it is in line. Receive's is the highest band's; for a transmission
    // on a lower one the sequence below writes its low-pass, reads the relays back, and puts receive's back
    // after it (hl2_filter_seq.h; docs/architecture/hl2.md, Safety).
    const bool may_key = kHl2TransmitBuilt;
    const auto filter_byte = [&] { return static_cast<uint8_t>((config.value >> 17) & 0x7F); };
    Hl2FilterSeq fseq{};
    hl2_filter_seq_init(&fseq, filter_byte(), 48000 / HL2_TX_SAMPLES_PER_PACKET);  // a packet down for 126 samples
    s_filter_idle.store(true);  // a new stream: nothing of the last one's is held
    Hl2Register config_tx = config, filter_read{};  // config with the byte the sequence wants in line
    hl2_n2adr_readback_register(&filter_read);
    uint8_t moved_to = 0;  // the byte of the sequence under way, for its log line
    s_tx_filter_asked.store(false);

    Hl2SequenceTracker seq{};
    Hl2Telemetry tel{};
    uint32_t packets = 0, clipped = 0;
    // Transmit, where it is built: each packet is then the session's to key (hl2_radio.h).
    bool keyed = false;
    int64_t last_keyed_us = -kTxRfHoldUs;
    s_applied_dial_hz.store(dial);
    bool tx_broken = false;  // a packet the codec refused: this stream sends receive's packets from then on
    int tx_carried = 0;      // receive samples no transmit packet has answered yet (hl2_tx_packets_due())
    if (kHl2TransmitBuilt) {
        hl2_radio_stream(may_key);
    }
    xStreamBufferReset(s_ring);  // nothing of an earlier stream; the reader is not running yet
    s_stream_receivers.store(receivers);  // after the reset: the count is what lets the reader at the ring
    s_ring_drops.store(0);
    s_stream_gen.fetch_add(1);
    s_streaming = true;
    set_state(Hl2State::Streaming);
    int64_t last_rx = esp_timer_get_time();
    int64_t next_status = last_rx + kStatusEveryUs;
    bool lost = false, replaced = false;
    uint32_t window_status0 = 0, window_clipped = 0;
    int64_t next_lna_check = last_rx + kLnaCheckUs;
    while (true) {
        const int64_t now = esp_timer_get_time();
        const EventBits_t bits = xEventGroupGetBits(s_events);
        if (!(bits & kActive)) {
            break;  // another radio was chosen
        }
        if (now - last_rx > kStreamLostUs || !(bits & kLinkUp)) {
            lost = true;
            break;
        }
        // The packet's layout changes with the number of receivers: a new stream, which sets the filters for
        // its bands. So not under a transmission, nor while the HL2 is still playing one out (kTxRfHoldUs).
        // Listen takes the radio the same way: its stream is another, with one wide receiver (listen_stream()).
        if ((s_want_receivers.load(std::memory_order_relaxed) != receivers || s_listen_on.load(std::memory_order_relaxed)) &&
            !keyed && !(kHl2TransmitBuilt && last_rx - last_keyed_us < kTxRfHoldUs) &&
            fseq.phase == Hl2FilterPhase::Idle) {
            replaced = true;
            break;
        }
        if (now >= next_status) {
            log_status(seq, packets, clipped, tel);
            next_status = now + kStatusEveryUs;
        }
        const int n = recv(sock, s_rx, sizeof s_rx, 0);
        Hl2RxPacket pkt;
        if (n <= 0 || !hl2_parse_rx_packet(s_rx, static_cast<size_t>(n), receivers, &pkt, s_iq, sizeof s_iq / sizeof s_iq[0])) {
            continue;
        }
        last_rx = esp_timer_get_time();
        ++packets;
        const uint32_t late_before = seq.out_of_order;
        const uint32_t missing = hl2_sequence_note(&seq, pkt.sequence);
        if (seq.out_of_order != late_before) {
            // A duplicate or a late packet: its place in the timeline was already written, zero-filled when it
            // went missing, so its samples would push every later block late. Counted, not written.
            continue;
        }
        for (uint32_t i = 0; i < missing && i < 400; ++i) {  // past ~1 s of loss the stream is lost anyway
            ring_write_packet(s_zero_frames, packet_values);
        }
        for (int i = 0; i < packet_values; ++i) {
            s_frames[i] = static_cast<float>(s_iq[i]) / 8388608.0f;
        }
        ring_write_packet(s_frames, packet_values);
        const uint32_t want = s_dial_hz.load(std::memory_order_relaxed);
        const int32_t want_shift = s_nco_shift_hz.load(std::memory_order_relaxed);
        // The band or its channels changed: retune and refilter from the next control packet on. Not under a
        // transmission, nor while the HL2 is still playing one out: a filter relay is never moved under RF. The
        // change waits; hl2_transport_dial() says the old dial until it is made.
        // Nor while the low-pass is away for a transmission, or on its way there or back.
        const bool rf_up = kHl2TransmitBuilt && (keyed || last_rx - last_keyed_us < kTxRfHoldUs ||
                                                 fseq.phase != Hl2FilterPhase::Idle);
        bool more_moved = false;
        for (int r = 1; r < receivers && !rf_up; ++r) {
            const uint32_t want_hz = s_want_nco_hz[r].load(std::memory_order_relaxed);
            Hl2Register moved{};
            if (want_hz != more_hz[r] && hl2_nco_register(r, want_hz, &moved)) {
                more_hz[r] = want_hz;
                nco_more[r] = moved;
                more_moved = true;
            }
        }
        if (more_moved && want == dial && want_shift == shift) {
            set_filters();
            hl2_filter_seq_set_rest(&fseq, filter_byte());  // Idle: rf_up is false
            ESP_LOGI(TAG, "the other receivers' NCOs%s Hz, N2ADR filters 0x%02x",
                     more_ncos_text(more_hz, receivers, true).text, (unsigned)((config.value >> 17) & 0x7F));
        }
        if ((want != dial || want_shift != shift) && !rf_up) {
            dial = want;
            s_applied_dial_hz.store(dial);
            shift = want_shift;
            if (!hl2_nco_register(0, static_cast<uint32_t>(static_cast<int64_t>(want) + shift), &nco)) {
                ESP_LOGE(TAG, "dial %lu Hz is outside the HL2's range; NCO kept", (unsigned long)want);
            }
            set_filters();
            hl2_filter_seq_set_rest(&fseq, filter_byte());
            ESP_LOGI(TAG, "NCO %lu Hz, N2ADR filters 0x%02x for %lu Hz", (unsigned long)nco.value,
                     (unsigned)((config.value >> 17) & 0x7F), (unsigned long)want);
        }
        const bool hears_itself = last_rx - last_keyed_us < kTxRfHoldUs;
        for (const Hl2Status& s : pkt.status) {
            if (may_key) {
                hl2_filter_seq_status(&fseq, s);
            }
            hl2_apply_status(s, &tel);
            // For the radio bar. Not a reading over 100 C: just after it is keyed this unit's word has read 250 C
            // with nothing wrong (hl2_tx.h), and the last believable one stays until the next.
            if ((tel.seen & 0x02) && hl2_temperature_c(tel.temperature_code) < 100.0f) {
                s_temperature_code.store(tel.temperature_code, std::memory_order_relaxed);
            }
            if (!s.command_response && s.address == 0 && !hears_itself) {
                ++window_status0;
                if (tel.adc_clipped) {
                    ++clipped;
                    ++window_clipped;
                }
            }
        }
        if (last_rx >= next_lna_check) {
            // More than 1% of a second's address-0 words clipped: 3 dB less gain.
            if (window_clipped * 100 > window_status0 && lna_db == kLnaFloorDb) {
                s_overload_until_us = last_rx + kStatusEveryUs;  // the slot bar says so for 15 s
            }
            if (window_clipped * 100 > window_status0 && lna_db > kLnaFloorDb) {
                lna_db = lna_db - kLnaStepDb < kLnaFloorDb ? kLnaFloorDb : lna_db - kLnaStepDb;
                hl2_lna_register(lna_db, &lna);
                ESP_LOGI(TAG, "ADC clipped in %lu of %lu status words: LNA %+d dB", (unsigned long)window_clipped,
                         (unsigned long)window_status0, lna_db);
            }
            window_status0 = window_clipped = 0;
            next_lna_check = last_rx + kLnaCheckUs;
        }
        if (!may_key || tx_broken) {
            send_receive_packet();
            continue;
        }
        // A packet down for each 126 samples the HL2 sent up, those of packets that never arrived included
        // while keyed: its transmit FIFO empties at 48 kHz, the rate each receiver's samples arrive at, so that
        // keeps the FIFO's depth. With one receiver that is a packet down for each one up.
        // A transmission begun since the last packet, and the low-pass it needs: receive's high-pass bit beside
        // it, so only the low-pass relays move. Where that is receive's own byte, read back when it was last put
        // in line, nothing moves and the sequence is not run.
        if (fseq.phase == Hl2FilterPhase::Idle && s_tx_filter_asked.exchange(false)) {
            const uint8_t tx_byte = static_cast<uint8_t>((filter_byte() & 0x40) | (s_tx_filter.load() & 0x3F));
            if (tx_byte != filter_byte() || fseq.rest_unread) {
                const int64_t left_us = s_tx_filter_by_us.load() - esp_timer_get_time();
                hl2_filter_seq_begin(&fseq, tx_byte, left_us > 0 ? static_cast<int>(left_us / 1000) : 0);
                moved_to = tx_byte;
            }
        }
        Hl2TxRegisters registers{};
        registers.config = config;
        registers.lna = lna;
        registers.rx_nco = nco;
        registers.more = receivers - 1;
        for (int r = 1; r < receivers; ++r) {
            registers.more_nco[r - 1] = nco_more[r];
        }
        if (!hl2_radio_registers(dial, &registers.tx_nco, &registers.drive, &registers.buffer, &registers.tx_lna)) {
            // No transmit NCO for this dial (one above the HL2's range): receive goes on, and the radio is not
            // ready to key until the dial is one it can reach.
            hl2_radio_stream(false);
            keyed = false;
            send_receive_packet();
            continue;
        }
        const uint32_t most = static_cast<uint32_t>(kHl2TxMaxCatchUpPackets);
        const uint32_t made_up = !keyed ? 0 : missing < most ? missing : most;
        const int due = hl2_tx_packets_due(&tx_carried, receivers, 1 + made_up);  // 1 + made_up with one receiver
        for (int i = 0; i < due && (i == 0 || keyed); ++i) {  // one that ended needs no making up
            const int64_t send_us = esp_timer_get_time();
            const Hl2FilterPacket fp = hl2_filter_seq_packet(&fseq);
            bool busy = false;
            keyed = hl2_radio_packet(send_us, tel, hl2_filter_seq_in_line(&fseq), s_tx_iq, &busy);
            if (keyed) {
                last_keyed_us = send_us;
            }
            // The transmission is over, or never keyed: hold, then receive's low-pass back.
            if (!busy && (fseq.phase == Hl2FilterPhase::Ready || fseq.phase == Hl2FilterPhase::Moving ||
                          fseq.phase == Hl2FilterPhase::Settling)) {
                hl2_filter_seq_end(&fseq);
            }
            // The sequence is over: its last step is as often a read's answer (above) as a packet counted here.
            if (fseq.phase == Hl2FilterPhase::Idle && moved_to != 0) {
                const Hl2FilterReport& fr = fseq.report;
                char line[200];
                snprintf(line, sizeof line,
                         "HL2 low-pass 0x%02x for a transmission, 0x%02x back: %s after %u packets, %u reads (%u differed, %u dropped, %u unanswered)%s",
                         (unsigned)moved_to, (unsigned)filter_byte(), fr.refused ? "not in line in time" : "in line",
                         (unsigned)fr.ready_packets, (unsigned)fr.reads, (unsigned)fr.differed, (unsigned)fr.dropped,
                         (unsigned)fr.unanswered, fr.restore_failed ? ", RECEIVE'S DID NOT READ BACK" : "");
                ESP_LOGI(TAG, "%s", line);
                if (fr.refused || fr.restore_failed) {
                    debug_log_line(line);
                }
                moved_to = 0;
            }
            s_filter_idle.store(fseq.phase == Hl2FilterPhase::Idle);
            if (((config_tx.value >> 17) & 0x7F) != fp.n2adr) {
                hl2_config_register(Hl2RxRate::Rate48k, receivers, &config_tx, fp.n2adr);
            }
            registers.config = fp.n2adr == filter_byte() ? config : config_tx;
            Hl2Register first{}, second{};
            hl2_tx_register_pair(registers, tx_seq, &first, &second);
            if (fp.read) {
                first = filter_read;
            } else if (fp.config) {
                first = registers.config;
            }
            if (hl2_encode_tx_packet(tx_seq, first, second, keyed ? s_tx_iq : nullptr, s_tx, sizeof s_tx)) {
                send_to(sock, hl2, s_tx, sizeof s_tx);
                ++tx_seq;
                continue;
            }
            // A register the codec refuses, which the ones made above never are: nothing more is keyed on this
            // stream, and a transmission under way ends here.
            tx_broken = true;
            keyed = false;
            hl2_radio_stream(false);
            ESP_LOGE(TAG, "a downstream packet did not encode (registers 0x%02x, 0x%02x): no transmit on this stream",
                     first.address, second.address);
            debug_log_line("HL2 downstream packet did not encode: no transmit on this stream");
            send_receive_packet();
        }
    }

    if (kHl2TransmitBuilt) {
        hl2_radio_stream(false);  // a transmission under way ends here: no more packets
    }
    s_streaming = false;  // the pipeline's run ends on its next should_stop
    s_stream_receivers.store(0);
    uint8_t stop[HL2_START_STOP_LEN];
    hl2_encode_stop(stop, sizeof stop);
    send_to(sock, hl2, stop, sizeof stop);
    log_status(seq, packets, clipped, tel);
    s_overload_until_us = 0;
    s_temperature_code = 0;
    if (replaced) {
        // Still the chosen radio: straight back to discovery, which finds it and starts the stream now wanted.
        if (s_listen_on.load()) {
            ESP_LOGI(TAG, "stream stopped after %lu packets: Listen takes the radio", (unsigned long)packets);
            debug_log_line("HL2 stream stopping for Listen");
        } else {
            ESP_LOGI(TAG, "stream stopped after %lu packets: the placement wants %d receiver(s)", (unsigned long)packets,
                     s_want_receivers.load());
            debug_log_line("HL2 stream restarting with another number of receivers");
        }
        set_state(Hl2State::Found);
        return;
    }
    set_state(lost ? Hl2State::Lost : Hl2State::Off);
    if (lost) {
        ESP_LOGW(TAG, "stream lost after %lu packets; back to discovery", (unsigned long)packets);
        debug_log_line("HL2 stream lost; looking for the radio again");
    } else {
        ESP_LOGI(TAG, "stream stopped after %lu packets: another radio was chosen", (unsigned long)packets);
        debug_log_line("HL2 stream stopped: another radio was chosen");
    }
}

// Listen's stream (above): one receiver at the rate asked for, its NCO in the middle of what is heard, the
// N2ADR filters and the LNA as receive sets them. Only receive's packets are sent (hl2_encode_control_packet(),
// which cannot set MOX), one for each 126 samples at 48 kHz as FT8's stream sends them. It ends when Listen is
// turned off or asks for another rate, and the task goes back to discovery and so to whichever stream is wanted.
static void listen_stream(int sock, const sockaddr_in& hl2)
{
    porta_listen_t want{};
    uint32_t seq = listen_wanted(&want);
    const uint8_t rate = want.rate;
    const uint32_t rate_hz = porta_listen_rate_hz(rate);
    Hl2Register config{}, nco{}, lna{};
    int lna_db = kLnaStartDb;
    if (rate_hz == 0 || !hl2_nco_register(0, want.center_hz, &nco) ||
        !hl2_config_register(static_cast<Hl2RxRate>(rate), 1, &config, hl2_n2adr_receive_filters(want.center_hz)) ||
        !hl2_lna_register(lna_db, &lna)) {
        ESP_LOGE(TAG, "listen: %lu Hz at rate %u is not something the HL2 does; Listen is off",
                 (unsigned long)want.center_hz, (unsigned)rate);
        s_listen_on.store(false);
        return;
    }
    uint32_t tx_seq = 0;
    const auto send_receive_packet = [&] {
        if (hl2_encode_control_packet(tx_seq, (tx_seq & 1) ? lna : config, nco, s_tx, sizeof s_tx)) {
            send_to(sock, hl2, s_tx, sizeof s_tx);
        }
        ++tx_seq;
    };
    for (int i = 0; i < 4; ++i) {
        send_receive_packet();
    }
    uint8_t start[HL2_START_STOP_LEN];
    hl2_encode_start(start, sizeof start);
    send_to(sock, hl2, start, sizeof start);
    ESP_LOGI(TAG, "listen: one receiver at %lu kHz, NCO %lu Hz, N2ADR filters 0x%02x, LNA %+d dB",
             (unsigned long)(rate_hz / 1000), (unsigned long)nco.value, (unsigned)((config.value >> 17) & 0x7F), lna_db);
    debug_log_line("HL2 listening");

    const int packet_values = 2 * 2 * hl2_samples_per_frame(1);
    const uint32_t up_per_down = rate_hz / 48000;  // packets up for each one down
    Hl2SequenceTracker seq_track{};
    Hl2Telemetry tel{};
    uint32_t packets = 0, clipped = 0;
    // The ring's last reader may still be in its read, which a reset waits out (FT8's ingest: 200 ms at most).
    for (int i = 0; i < 40 && xStreamBufferReset(s_ring) != pdPASS; ++i) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    s_ring_drops.store(0);
    s_listen_lost.store(0);
    s_listen_lna_db.store(lna_db);
    s_listen_gen.fetch_add(1);
    s_listening = true;
    if (s_listen_task) {
        xTaskNotifyGive(s_listen_task);
    }
    set_state(Hl2State::Listening);
    int64_t last_rx = esp_timer_get_time();
    int64_t next_status = last_rx + kStatusEveryUs;
    int64_t next_lna_check = last_rx + kLnaCheckUs;
    uint32_t window_status0 = 0, window_clipped = 0;
    bool lost = false;
    while (true) {
        const int64_t now = esp_timer_get_time();
        const EventBits_t bits = xEventGroupGetBits(s_events);
        if (!(bits & kActive) || !s_listen_on.load(std::memory_order_relaxed)) {
            break;
        }
        if (now - last_rx > kStreamLostUs || !(bits & kLinkUp)) {
            lost = true;
            break;
        }
        if (s_listen_seq.load(std::memory_order_relaxed) != seq) {
            porta_listen_t moved{};
            seq = listen_wanted(&moved);
            if (moved.rate != rate) {
                break;  // another rate is another stream
            }
            if (moved.center_hz != want.center_hz) {
                Hl2Register to{};
                if (hl2_nco_register(0, moved.center_hz, &to)) {
                    nco = to;
                    hl2_config_register(static_cast<Hl2RxRate>(rate), 1, &config, hl2_n2adr_receive_filters(moved.center_hz));
                    ESP_LOGI(TAG, "listen: NCO %lu Hz, N2ADR filters 0x%02x", (unsigned long)nco.value,
                             (unsigned)((config.value >> 17) & 0x7F));
                }
            }
            want = moved;
        }
        if (now >= next_status) {
            log_status(seq_track, packets, clipped, tel);
            next_status = now + kStatusEveryUs;
        }
        const int n = recv(sock, s_rx, sizeof s_rx, 0);
        Hl2RxPacket pkt;
        if (n <= 0 || !hl2_parse_rx_packet(s_rx, static_cast<size_t>(n), 1, &pkt, s_iq, sizeof s_iq / sizeof s_iq[0])) {
            continue;
        }
        last_rx = esp_timer_get_time();
        ++packets;
        const uint32_t late_before = seq_track.out_of_order;
        const uint32_t missing = hl2_sequence_note(&seq_track, pkt.sequence);
        if (seq_track.out_of_order != late_before) {
            continue;
        }
        if (missing) {
            s_listen_lost.fetch_add(missing, std::memory_order_relaxed);
        }
        for (uint32_t i = 0; i < missing && i < 400; ++i) {
            ring_write_packet(s_zero_frames, packet_values);
        }
        for (int i = 0; i < packet_values; ++i) {
            s_frames[i] = static_cast<float>(s_iq[i]) / 8388608.0f;
        }
        ring_write_packet(s_frames, packet_values);
        for (const Hl2Status& st : pkt.status) {
            hl2_apply_status(st, &tel);
            if ((tel.seen & 0x02) && hl2_temperature_c(tel.temperature_code) < 100.0f) {
                s_temperature_code.store(tel.temperature_code, std::memory_order_relaxed);
            }
            if (!st.command_response && st.address == 0) {
                ++window_status0;
                if (tel.adc_clipped) {
                    ++clipped;
                    ++window_clipped;
                    s_listen_clipped_us.store(last_rx, std::memory_order_relaxed);
                }
            }
        }
        if (last_rx >= next_lna_check) {
            // As FT8's stream does: more than 1% of a second's address-0 words clipped is 3 dB less gain.
            if (window_clipped * 100 > window_status0 && lna_db > kLnaFloorDb) {
                lna_db = lna_db - kLnaStepDb < kLnaFloorDb ? kLnaFloorDb : lna_db - kLnaStepDb;
                hl2_lna_register(lna_db, &lna);
                s_listen_lna_db.store(lna_db);
                ESP_LOGI(TAG, "listen: ADC clipped in %lu of %lu status words: LNA %+d dB", (unsigned long)window_clipped,
                         (unsigned long)window_status0, lna_db);
            }
            window_status0 = window_clipped = 0;
            next_lna_check = last_rx + kLnaCheckUs;
        }
        if (packets % up_per_down == 0) {
            send_receive_packet();
        }
    }
    s_listening = false;
    uint8_t stop[HL2_START_STOP_LEN];
    hl2_encode_stop(stop, sizeof stop);
    send_to(sock, hl2, stop, sizeof stop);
    log_status(seq_track, packets, clipped, tel);
    s_temperature_code = 0;
    if (lost) {
        set_state(Hl2State::Lost);
        ESP_LOGW(TAG, "listen: stream lost after %lu packets; back to discovery", (unsigned long)packets);
        debug_log_line("HL2 stream lost while listening; looking for the radio again");
        return;
    }
    set_state((xEventGroupGetBits(s_events) & kActive) ? Hl2State::Found : Hl2State::Off);
    ESP_LOGI(TAG, "listen: stream stopped after %lu packets", (unsigned long)packets);
    debug_log_line("HL2 listening stopped");
}

static void hl2_task(void* /*arg*/)
{
    // Ethernet starts here rather than in hl2_transport_set_active(): installing the driver and resetting the
    // PHY takes seconds, and that runs on the main loop, which answers the sidekick; choosing the HL2 there held
    // it 1.9 s and the choice timed out (bench, 2026-11-20).
    if (!start_ethernet()) {
        debug_log_line("HL2 Ethernet could not start; no HL2 receive");
        s_failed = true;
        vTaskDelete(nullptr);
        return;
    }
    const int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    const int on = 1;
    timeval timeout = {0, kRecvTimeoutMs * 1000};
    sockaddr_in local = {};
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    if (sock < 0 || setsockopt(sock, SOL_SOCKET, SO_BROADCAST, &on, sizeof on) != 0 ||
        setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout) != 0 ||
        bind(sock, reinterpret_cast<sockaddr*>(&local), sizeof local) != 0) {
        ESP_LOGE(TAG, "UDP socket failed; the HL2 path is stopped");
        debug_log_line("HL2 UDP socket failed; no HL2 receive this boot");
        vTaskDelete(nullptr);
        return;
    }
    while (true) {
        xEventGroupWaitBits(s_events, kLinkUp | kActive, pdFALSE, pdTRUE, portMAX_DELAY);
        sockaddr_in hl2 = {};
        Hl2DiscoveryReply reply{};
        if (!discover(sock, &hl2, &reply)) {
            continue;
        }
        const uint8_t* a = reinterpret_cast<const uint8_t*>(&hl2.sin_addr.s_addr);
        uint8_t derived[4];
        hl2_link_local_ipv4(reply.mac, false, derived);
        if (memcmp(derived, s_our_ip, sizeof derived) == 0) {
            // Same last two MAC bytes: one address for two boards (docs/roadmap/hl2-support.md, Decided). Never stream then.
            ESP_LOGE(TAG, "the HL2's link-local address is ours (%u.%u.%u.%u); not streaming", a[0], a[1], a[2], a[3]);
            debug_log_line("HL2 address collides with this P4's; HL2 receive stopped this boot");
            break;
        }
        s_gateware.store(reply.gateware_major << 8 | reply.gateware_minor);
        uint64_t mac = 0;
        for (uint8_t byte : reply.mac) {
            mac = mac << 8 | byte;
        }
        s_mac.store(mac);
        char line[128];
        snprintf(line, sizeof line, "HL2 found at %u.%u.%u.%u: gateware %u.%u, %u receivers, %.1f C", a[0], a[1],
                 a[2], a[3], reply.gateware_major, reply.gateware_minor, reply.receivers,
                 hl2_temperature_c(reply.temperature_code));
        ESP_LOGI(TAG, "%s", line);
        debug_log_line(line);
        if (s_listen_on.load()) {
            listen_stream(sock, hl2);
        } else {
            stream(sock, hl2);
        }
    }
    close(sock);
    vTaskDelete(nullptr);
}

static bool s_started = false;  // main loop only

bool hl2_transport_set_active(bool active)
{
    if (!active) {
        if (s_events) {
            xEventGroupClearBits(s_events, kActive);  // the task sends stop on its next packet or timeout
        }
        set_state(Hl2State::Off);
        return true;
    }
    if (s_failed) {
        return false;
    }
    if (!s_started) {
        if (!s_events) {
            s_events = xEventGroupCreate();
        }
        if (!s_ring) {
            s_ring = xStreamBufferCreateStatic(kRingBytes, 2 * sizeof(float), s_ring_storage, &s_ring_struct);
        }
        // Core 0, with the main loop; core 1 is decode's (docs/architecture/main_board.md, Tasks). The task starts
        // Ethernet, off this loop (hl2_task()).
        if (!s_events || !s_ring || xTaskCreatePinnedToCore(hl2_task, "hl2_rx", 6144, nullptr, 5, nullptr, 0) != pdPASS) {
            ESP_LOGE(TAG, "could not create the HL2 task");
            debug_log_line("HL2 Ethernet could not start; no HL2 receive");
            s_failed = true;
            return false;
        }
        s_started = true;
    }
    if (s_state.load() == static_cast<int>(Hl2State::Off)) {
        set_state((xEventGroupGetBits(s_events) & kLinkUp) ? Hl2State::Silent : Hl2State::NoLink);
    }
    xEventGroupSetBits(s_events, kActive);
    return true;
}

const char* hl2_transport_state_name(void)
{
    switch (static_cast<Hl2State>(s_state.load())) {
        case Hl2State::Off:
            return "off";
        case Hl2State::NoLink:
            return "nolink";
        case Hl2State::Silent:
            return "silent";
        case Hl2State::Busy:
            return "busy";
        case Hl2State::Found:
            return "found";
        case Hl2State::Streaming:
            return "streaming";
        case Hl2State::Lost:
            return "lost";
        case Hl2State::Listening:
            return "listening";
    }
    return "off";
}

float hl2_transport_temperature_c(void)
{
    const uint16_t code = s_temperature_code.load(std::memory_order_relaxed);
    return code ? hl2_temperature_c(code) : 0.0f;
}

bool hl2_transport_overloaded(void)
{
    return esp_timer_get_time() < s_overload_until_us.load();
}

uint32_t hl2_transport_dial(void)
{
    return s_applied_dial_hz.load();
}

void hl2_transport_set_dial(uint32_t hz)
{
    if (hz == 0 || hz == s_dial_hz.load()) {
        return;
    }
    s_dial_hz.store(hz);
    // Each decode carries the dial its slot was heard on (dial_history.h); the main loop owns the history.
    dial_history_note(rtc_now_ms(), hz);
    ESP_LOGI(TAG, "dial %lu Hz", (unsigned long)hz);
}

bool hl2_audio_ready(void)
{
    return s_streaming;
}

void hl2_transport_tx_filter(uint8_t tx_filter, int deadline_ms)
{
    s_tx_filter.store(tx_filter);
    s_tx_filter_by_us.store(esp_timer_get_time() + static_cast<int64_t>(deadline_ms) * 1000);
    s_tx_filter_asked.store(true);
}

bool hl2_transport_filter_idle(void)
{
    return s_filter_idle.load();
}

bool hl2_audio_should_stop(void* /*ctx*/)
{
    return !s_streaming;
}

uint32_t hl2_audio_take_frontend_us(void* /*ctx*/)
{
    return s_frontend_us.exchange(0, std::memory_order_relaxed);
}

void hl2_audio_set_placement(const RxPlacement* placement)
{
    const int n = placement && placement->n <= RX_MAX_CHANNELS ? placement->n : 0;
    int receivers = 1;
    for (int c = 0; c < n; ++c) {
        const int r = placement->placed[c].stream;
        if (r < 0 || r >= kMaxReceivers) {
            continue;  // hl2_rx_place() never places one there
        }
        s_receiver_of[c].store(r);
        s_center_hz[c].store(placement->placed[c].center_hz);
        if (r > 0) {
            s_want_nco_hz[r].store(placement->placed[c].stream_hz);
        }
        receivers = r + 1 > receivers ? r + 1 : receivers;
    }
    s_placed.store(n);
    // Receiver 0 carries the first channel: its NCO follows the dial, this far from it.
    s_nco_shift_hz.store(n > 0 ? static_cast<int32_t>(placement->placed[0].stream_hz - placement->radio_dial_hz) : 0);
    s_want_receivers.store(receivers);
    s_channels_request.fetch_add(1);
}

// Sets the front ends up for the channels the run placed, if they are not already, and empties them for a new
// stream. All are set up together, so they decimate in step and each read gives each channel the same count.
// Ingest task.
static void ensure_frontends(void)
{
    const uint32_t gen = s_stream_gen.load();
    const uint32_t request = s_channels_request.load();
    if (request != s_reader_request) {
        const int placed = s_placed.load();
        const int32_t shift = s_nco_shift_hz.load();
        s_ready = 0;
        for (int c = 0; c < placed; ++c) {
            iq_frontend_config_t config = kHl2RxFrontendConfig;
            config.center_hz = static_cast<double>(s_center_hz[c].load());
            if (iq_frontend_init(&s_frontends[c], &config) != IQ_FRONTEND_OK) {
                break;
            }
            s_ready = c + 1;
        }
        if (placed == 2) {
            ESP_LOGI(TAG, "front ends %ld Hz and %ld Hz from the NCO, the NCO %+ld Hz from the dial: %s",
                     (long)s_center_hz[0].load(), (long)s_center_hz[1].load(), (long)shift,
                     s_ready == placed ? "ok" : "init failed");
        }
        if (s_ready == 0) {
            ESP_LOGE(TAG, "I/Q front end init failed: the HL2 cannot be decoded");
            debug_log_line("HL2 I/Q front end init failed; no HL2 decode");
        }
    } else if (gen != s_reader_gen) {
        for (int c = 0; c < s_ready; ++c) {
            iq_frontend_reset(&s_frontends[c]);  // a new stream: no filter history from the last one
        }
    }
    s_reader_request = request;
    s_reader_gen = gen;
}

// Every channel placed, each from its receiver's I/Q.
int hl2_audio_read_ft8_samples(void* /*ctx*/, float* const* outs, int n_channels, int max_samples)
{
    if (!s_ring || !outs || n_channels < 1 || n_channels > RX_MAX_CHANNELS || max_samples <= 0) {
        return 0;
    }
    float* out = outs[0];
    ensure_frontends();
    if (s_ready == 0) {
        return 0;
    }
    const int receivers = s_stream_receivers.load();
    for (int c = 0; c < n_channels && c < s_ready; ++c) {
        if (receivers < 1 || s_receiver_of[c].load() >= receivers) {
            vTaskDelay(pdMS_TO_TICKS(20));  // the stream has not restarted with the receivers this run placed yet
            return 0;
        }
    }
    const size_t frame_bytes = static_cast<size_t>(receivers) * 2 * sizeof(float);
    size_t frames = kReadFrames;
    while (frames > 1 && iq_frontend_output_capacity(&s_frontends[0], frames) > static_cast<size_t>(max_samples)) {
        frames /= 2;
    }
    const size_t got = xStreamBufferReceive(s_ring, s_read_frames, frames * frame_bytes, pdMS_TO_TICKS(200));
    if (got < frame_bytes || receivers != s_stream_receivers.load()) {
        return 0;  // nothing yet, or the stream was replaced under the read: its frames are another size
    }
    const size_t n_frames = got / frame_bytes;
    const int64_t t0 = esp_timer_get_time();
    // One receiver's frames out of the chunk: the chunk itself when there is one receiver.
    int loaded = receivers == 1 ? 0 : -1;
    const auto frames_of = [&](int r) -> const float* {
        if (receivers == 1) {
            return s_read_frames;
        }
        if (loaded != r) {
            for (size_t i = 0; i < n_frames; ++i) {
                s_one_frames[2 * i] = s_read_frames[(i * receivers + r) * 2];
                s_one_frames[2 * i + 1] = s_read_frames[(i * receivers + r) * 2 + 1];
            }
            loaded = r;
        }
        return s_one_frames;
    };
    int n = iq_frontend_process(&s_frontends[0], frames_of(s_receiver_of[0].load()), n_frames, out,
                                static_cast<size_t>(max_samples));
    for (int c = 1; c < n_channels; ++c) {
        const bool ready = c < s_ready;
        const int nc = ready ? iq_frontend_process(&s_frontends[c], frames_of(s_receiver_of[c].load()), n_frames,
                                                   outs[c], static_cast<size_t>(max_samples))
                             : 0;
        if (!ready && n > 0) {
            memset(outs[c], 0, static_cast<size_t>(n) * sizeof(float));  // silence, in step with the first channel
        } else if (nc != n) {
            // Set up together, they decimate in step; a mismatch would slide one channel against the other.
            static bool logged = false;
            if (!logged) {
                logged = true;
                ESP_LOGE(TAG, "channel %d gave %d samples to the first's %d", c, nc, n);
            }
            if (nc < n) n = nc;
        }
    }
    s_frontend_us.fetch_add(static_cast<uint32_t>(esp_timer_get_time() - t0), std::memory_order_relaxed);
    return n > 0 ? n : 0;
}

bool hl2_transport_mac(char* out, size_t cap)
{
    const uint64_t mac = s_mac.load();
    if (mac == 0 || !out || cap < 13) return false;
    snprintf(out, cap, "%012llX", static_cast<unsigned long long>(mac));
    return true;
}

bool hl2_transport_gateware(unsigned* major, unsigned* minor)
{
    const int g = s_gateware.load();
    if (g < 0) return false;
    *major = static_cast<unsigned>(g >> 8);
    *minor = static_cast<unsigned>(g & 0xff);
    return true;
}

bool hl2_transport_listen(const porta_listen_t* want)
{
    if (!want) {
        s_listen_on.store(false);
        return true;
    }
    if (!s_listen_task) {
        // Core 1, decode's: Listen runs only while nothing is decoded.
        if (xTaskCreatePinnedToCore(listen_task, "hl2_listen", 6144, nullptr, 4, &s_listen_task, 1) != pdPASS) {
            s_listen_task = nullptr;
            ESP_LOGE(TAG, "could not create Listen's task");
            return false;
        }
    }
    const porta_listen_t& w = s_listen_want;  // the main loop is its one writer
    if (w.rate != want->rate || w.center_hz != want->center_hz || w.view_lo_hz != want->view_lo_hz ||
        w.view_hi_hz != want->view_hi_hz || w.carrier_hz != want->carrier_hz || w.lower != want->lower) {
        portENTER_CRITICAL(&s_listen_lock);
        s_listen_want = *want;
        s_listen_seq.fetch_add(1);
        portEXIT_CRITICAL(&s_listen_lock);
    }
    s_listen_on.store(true);
    return true;
}

bool hl2_transport_listen_on(void)
{
    return s_listen_on.load();
}
