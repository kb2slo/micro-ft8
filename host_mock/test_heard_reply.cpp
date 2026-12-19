// heard_reply: the decode a reply names, rebuilt from its heard-ring record (heard_reply.h). A decode's id is its
// record's seq, so this is all the main board keeps for a reply.

#include <cstdio>
#include <cstring>
#include <vector>

#include "heard_reply.h"

static int g_fails = 0;

static void check(bool ok, const char* msg)
{
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

static HeardDecode decode(const char* text, const char* sender, uint32_t dial_hz, uint8_t slot_len_ds, bool cq, bool odd)
{
    HeardDecode d{};
    d.text = text;
    d.sender = sender;
    d.slot_idx = 119842128;
    d.dial_hz = dial_hz;
    d.offset_hz = 1344;
    d.snr = -12;
    d.slot_len_ds = slot_len_ds;
    d.is_cq = cq;
    d.odd_slot = odd;
    return d;
}

int main()
{
    std::vector<HeardRecord> records(256);
    std::vector<HeardCallSlot> calls(64);
    std::vector<uint16_t> scratch(256);
    HeardRing ring{};
    check(heard_ring_init(&ring, {records.data(), 256, calls.data(), 64, scratch.data()}), "the ring starts");

    const uint32_t cq = heard_ring_add(&ring, decode("CQ K1ABC FN42", "K1ABC", 14074000, 150, true, true));
    const uint32_t to_me = heard_ring_add(&ring, decode("KB2SLO W9XYZ -07", "W9XYZ", 7047500, 75, false, false));
    const uint32_t hashed = heard_ring_add(&ring, decode("<KB2SLO> PJ4/K1ABC RR73", "PJ4/K1ABC", 14080000, 75, false, true));
    const uint32_t dx = heard_ring_add(&ring, decode("CQ DX JA1XYZ PM95", "JA1XYZ", 21074000, 150, true, false));
    HeardDecode ours = decode("K1ABC KB2SLO EN52", "", 14074000, 150, false, false);
    ours.tx = kHeardTx;
    const uint32_t tx = heard_ring_add(&ring, ours);

    UiRxLine line;
    check(heard_reply_line(heard_ring_at(&ring, cq), "KB2SLO", &line), "a CQ in the ring is found by its seq");
    check(line.text == "CQ K1ABC FN42" && line.field1 == "CQ" && line.field2 == "K1ABC" && line.field3 == "FN42",
          "with its text and its fields as the decoder splits them");
    check(line.is_cq && !line.is_to_me && !line.is_recent_qso, "a CQ, not to us");
    check(line.snr == -12 && line.offset_hz == 1344, "its SNR and offset");
    check(line.slot_id == 1, "its slot's parity, an odd one");
    check(line.channel.dial_hz == 14074000u && line.channel.mode == RxMode::FT8, "on its channel: 20 m FT8");

    check(heard_reply_line(heard_ring_at(&ring, to_me), "KB2SLO", &line) && line.is_to_me && !line.is_cq &&
              line.field2 == "W9XYZ" && line.field3 == "-07", "a report to us is to us, from its sender");
    check(line.slot_id == 0 && line.channel.dial_hz == 7047500u && line.channel.mode == RxMode::FT4,
          "an even slot, on 40 m FT4");
    check(heard_reply_line(heard_ring_at(&ring, to_me), "K1ABC", &line) && !line.is_to_me, "and not to another call");
    check(heard_reply_line(heard_ring_at(&ring, to_me), "", &line) && !line.is_to_me, "nor to a station with no call set");

    check(heard_reply_line(heard_ring_at(&ring, hashed), "KB2SLO", &line) && line.is_to_me && line.field2 == "PJ4/K1ABC",
          "a call in <> addressed to us is still to us");
    check(heard_reply_line(heard_ring_at(&ring, dx), "KB2SLO", &line) && line.is_cq && line.field2 == "JA1XYZ" &&
              line.field3 == "PM95", "a CQ DX gives its caller");

    UiRxLine untouched;
    untouched.text = "as it was";
    check(!heard_reply_line(heard_ring_at(&ring, tx), "KB2SLO", &untouched) && untouched.text == "as it was",
          "our own transmission is no decode to reply to");
    check(!heard_reply_line(heard_ring_at(&ring, 0), "KB2SLO", &untouched) &&
              !heard_reply_line(heard_ring_at(&ring, tx + 1), "KB2SLO", &untouched), "nor is a seq never written");

    // A busy four-channel station: a decode 200 decodes back, far past the 64 once kept for a reply, is found.
    for (int i = 0; i < 200; ++i) {
        heard_ring_add(&ring, decode("CQ W1AW FN31", "W1AW", 14074000, 150, true, (i & 1) != 0));
    }
    check(heard_reply_line(heard_ring_at(&ring, cq), "KB2SLO", &line) && line.field2 == "K1ABC",
          "a decode 200 decodes back is still answered");
    // Written over, it is gone, and says so.
    for (int i = 0; i < 64; ++i) {
        heard_ring_add(&ring, decode("CQ W1AW FN31", "W1AW", 14074000, 150, true, false));
    }
    check(!heard_reply_line(heard_ring_at(&ring, cq), "KB2SLO", &untouched), "one the ring has written over is not");

    if (g_fails) {
        fprintf(stderr, "test_heard_reply: %d failure(s)\n", g_fails);
        return 1;
    }
    printf("test_heard_reply: ok\n");
    return 0;
}
