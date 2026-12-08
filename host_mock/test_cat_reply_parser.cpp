// cat_reply_parser: the replies the firmware reads back from a QMX
// (components/radio_control/include/cat_reply_parser.h).

#include <cstdio>
#include <cstring>

#include "cat_reply_parser.h"

static int g_fails = 0;

static void feed(cat_reply_parser_t* parser, const char* text)
{
    cat_reply_parser_feed(parser, reinterpret_cast<const uint8_t*>(text), strlen(text));
}

static void expect(int got, int want, const char* msg)
{
    if (got != want) {
        fprintf(stderr, "FAIL: %s (got %d want %d)\n", msg, got, want);
        ++g_fails;
    }
}

int main()
{
    // A constructed parser holds no reading, version or frame, whatever fields it has.
    {
        cat_reply_parser_t fresh;
        memset(&fresh, 0x5a, sizeof(fresh));
        cat_reply_parser_init(&fresh);
        expect(fresh.pc_tenths, -1, "init: PC");
        expect(fresh.sw_hundredths, -1, "init: SW");
        expect(fresh.fa_hz, -1, "init: FA");
        expect(fresh.sr_lock, -1, "init: SR");
        expect(fresh.q9_iq, -1, "init: Q9");
        expect(fresh.if_hz, -1, "init: IF frequency");
        expect(fresh.if_tx, -1, "init: IF tx");
        expect(fresh.if_mode, -1, "init: IF mode");
        expect(fresh.if_split, -1, "init: IF split");
        expect((int)fresh.if_changes, 0, "init: IF change count");
        expect(fresh.vn[0], 0, "init: version");
        expect(fresh.frame[0], 0, "init: frame");
        expect((int)fresh.frame_len, 0, "init: frame length");
        expect(fresh.escape_state, 0, "init: escape state");
    }

    cat_reply_parser_t parser;
    cat_reply_parser_init(&parser);
    cat_reply_parser_reset(&parser);
    expect(parser.sw_hundredths, -1, "nothing heard reads as none: SW");
    expect(parser.fa_hz, -1, "nothing heard reads as none: FA");
    expect(parser.pc_tenths, -1, "nothing heard reads as none: PC");
    expect(parser.sr_lock, -1, "nothing heard reads as none: SR");

    feed(&parser, "SW140;");
    expect(parser.sw_hundredths, 140, "SW reply is hundredths");
    feed(&parser, "PC45;");
    expect(parser.pc_tenths, 45, "PC reply is tenths of a watt");
    feed(&parser, "FA00014000000;");
    expect(parser.fa_hz, 14000000, "FA reply is the eleven-digit frequency");

    cat_reply_parser_reset(&parser);
    feed(&parser, "?;");
    feed(&parser, "SW;");
    feed(&parser, "ID020;");
    expect(parser.sw_hundredths, -1, "a refusal, an empty SW and other replies are ignored");
    expect(parser.fa_hz, -1, "and do not set FA");

    // SR is the SWR-protection lock: 1 locked, 0 clear. An empty SR is not a reading.
    cat_reply_parser_reset(&parser);
    feed(&parser, "SR1;");
    expect(parser.sr_lock, 1, "SR1 is locked");
    feed(&parser, "SR0;");
    expect(parser.sr_lock, 0, "SR0 is clear");
    cat_reply_parser_reset(&parser);
    feed(&parser, "SR;?;");
    expect(parser.sr_lock, -1, "an empty SR and a refusal are not a reading");

    // Q9 is the QMX's receive output: 1 IQ, 0 audio. The reply may or may not have a space.
    expect(parser.q9_iq, -1, "nothing heard reads as none: Q9");
    feed(&parser, "Q91;");
    expect(parser.q9_iq, 1, "Q91 is IQ");
    feed(&parser, "Q90;");
    expect(parser.q9_iq, 0, "Q90 is audio");
    feed(&parser, "Q9 1;");
    expect(parser.q9_iq, 1, "a spaced Q9 1 reads the same");
    cat_reply_parser_init(&parser);
    feed(&parser, "Q9;?;");
    expect(parser.q9_iq, -1, "an empty Q9 and a refusal are not a reading");
    // Like the version, the reading survives reset(): Tune, an SWR lock query or the end of a
    // transmission must not turn an answered Q9 into "unanswered".
    feed(&parser, "Q91;");
    cat_reply_parser_reset(&parser);
    expect(parser.q9_iq, 1, "reset keeps Q9");

    // The radio appends terminal display codes after some replies; the next reply
    // must still parse, which it did not when they stayed in the frame.
    cat_reply_parser_reset(&parser);
    feed(&parser, "SW140;\x1b[7m\x1b[m\x1b[7m\x1b[m");
    expect(parser.sw_hundredths, 140, "display codes after a reply leave it intact");
    feed(&parser, "SW120;");
    expect(parser.sw_hundredths, 120, "and the next reply after them parses");
    feed(&parser, "\x1b[7;31mFA00007000000;");
    expect(parser.fa_hz, 7000000, "a code with parameters before a reply is skipped");
    feed(&parser, "\x1bXSW150;");
    expect(parser.sw_hundredths, 150, "a two-byte escape is skipped");

    // A reply split across two reads, as USB delivers them.
    cat_reply_parser_reset(&parser);
    feed(&parser, "FA0001");
    expect(parser.fa_hz, -1, "half a frame is not a reply");
    feed(&parser, "4225000;");
    expect(parser.fa_hz, 14225000, "a split reply parses when the rest arrives");

    // Junk that never ends must not overflow the frame, and must not block the next reply.
    cat_reply_parser_reset(&parser);
    char junk[200];
    memset(junk, 'x', sizeof(junk) - 1);
    junk[sizeof(junk) - 1] = 0;
    feed(&parser, junk);
    feed(&parser, ";SW133;");
    expect(parser.sw_hundredths, 133, "a long run of junk is dropped and the next reply parses");

    cat_reply_parser_reset(&parser);
    feed(&parser, "SW99999999999;");
    expect(parser.sw_hundredths, -1, "a value too big to be a reading is ignored");

    cat_reply_parser_reset(&parser);
    feed(&parser, "SW140;FA00014000000;PC45;");
    cat_reply_parser_reset(&parser);
    expect(parser.sw_hundredths, -1, "reset forgets SW");
    expect(parser.fa_hz, -1, "reset forgets FA");
    expect(parser.pc_tenths, -1, "reset forgets PC");

    // IF: the Kenwood layout, 14.074 MHz, receiving, mode 6, split off, in a reply with a
    // display code after it.
    cat_reply_parser_reset(&parser);
    expect(parser.if_hz, -1, "nothing heard reads as none: IF");
    feed(&parser, "IF00014074000    00000000000" "0" "6" "0" "0" "0" "0" "00" "0;\x1b[7m");
    expect(parser.if_hz, 14074000, "IF reply carries the frequency");
    expect(parser.if_tx, 0, "IF reply: receiving");
    expect(parser.if_mode, 6, "IF reply: mode digit");
    expect(parser.if_split, 0, "IF reply: split off");
    feed(&parser, "IF00007074000    00000000000" "1" "6" "0" "0" "0" "0" "00" "0;");
    expect(parser.if_tx, 1, "IF reply: transmitting");
    expect(parser.if_hz, 7074000, "a later IF replaces the first");
    cat_reply_parser_reset(&parser);
    feed(&parser, "IF0001407400;");
    expect(parser.if_hz, -1, "a short IF is ignored");
    feed(&parser, "IF0001407400x    00000000000" "0" "6" "0" "0" "0" "0" "00" "0;");
    expect(parser.if_hz, -1, "an IF with a non-digit in the frequency is ignored");
    cat_reply_parser_reset(&parser);
    expect(parser.if_tx, -1, "reset forgets IF");

    // A push (AI2;) and an answer to IF; look alike; only a reply that differs from the one before
    // counts, and reset() does not clear the count.
    cat_reply_parser_reset(&parser);
    const uint32_t base = parser.if_changes;
    feed(&parser, "IF00014074000    00000000000" "0" "6" "0" "0" "0" "0" "00" "0;");
    expect(parser.if_changes, base + 1, "the first IF after a reset is a change");
    feed(&parser, "IF00014074000    00000000000" "0" "6" "0" "0" "0" "0" "00" "0;");
    expect(parser.if_changes, base + 1, "the same IF again is not");
    feed(&parser, "IF00014074100    00000000000" "0" "6" "0" "0" "0" "0" "00" "0;");
    expect(parser.if_changes, base + 2, "a knob turn is");
    feed(&parser, "IF00014074100    00000000000" "1" "6" "0" "0" "0" "0" "00" "0;");
    expect(parser.if_changes, base + 3, "TX starting is");
    feed(&parser, "IF00014074100    00000000000" "1" "3" "0" "0" "0" "0" "00" "0;");
    expect(parser.if_changes, base + 4, "a mode change is");
    feed(&parser, "IF00014074100    00000000000" "1" "3" "0" "0" "1" "0" "00" "0;");
    expect(parser.if_changes, base + 5, "split is");
    feed(&parser, "IF0001407410;");
    expect(parser.if_changes, base + 5, "a short IF is not");
    cat_reply_parser_reset(&parser);
    expect(parser.if_changes, base + 5, "reset keeps the count");

    // VN: the firmware version string, which survives reset() (a transmission's end calls it)
    // and goes only on forget_version().
    cat_reply_parser_reset(&parser);
    feed(&parser, "VN1_04_004;");
    expect(strcmp(parser.vn, "1_04_004"), 0, "VN reply is the version string");
    feed(&parser, "SW140;");
    cat_reply_parser_reset(&parser);
    expect(strcmp(parser.vn, "1_04_004"), 0, "reset keeps the firmware version");

    // UI: who the radio is, kept and forgotten as the version is. A radio that does not know the
    // command answers "?;", which is none.
    expect(parser.ui[0], 0, "no identity before UI answers");
    feed(&parser, "?;");
    expect(parser.ui[0], 0, "an unknown command's answer is no identity");
    feed(&parser, "UI;");
    feed(&parser, "UI12;");
    expect(parser.ui[0], 0, "an empty or short answer is no identity");
    feed(&parser, "UI0123-ABCD;");
    expect(strcmp(parser.ui, "0123-ABCD"), 0, "UI reply is the identity");
    feed(&parser, "UI01 23;");
    expect(strcmp(parser.ui, "0123-ABCD"), 0, "an answer with a space in it keeps the last");
    cat_reply_parser_reset(&parser);
    expect(strcmp(parser.ui, "0123-ABCD"), 0, "reset keeps the identity");
    feed(&parser, "VN;");
    expect(strcmp(parser.vn, "1_04_004"), 0, "an empty VN is ignored");
    feed(&parser, "VN1_04_0 04;");
    expect(strcmp(parser.vn, "1_04_004"), 0, "a VN with a space in it is ignored");
    feed(&parser, "VN12345678901234567;");
    expect(strcmp(parser.vn, "1_04_004"), 0, "a VN too long to be a version is ignored");
    feed(&parser, "VN1_04_005;");
    expect(strcmp(parser.vn, "1_04_005"), 0, "a later VN replaces it");
    cat_reply_parser_forget_version(&parser);
    expect(parser.vn[0], 0, "forget clears the version");
    expect(parser.ui[0], 0, "and the identity");

    // MM: a Menu Manager value, counted; "?;": a refusal, counted. Neither count is reset.
    {
        cat_reply_parser_t mm;
        cat_reply_parser_init(&mm);
        expect((int)mm.mm_replies, 0, "init: no MM reply");
        expect((int)mm.refusals, 0, "init: no refusal");
        feed(&mm, "MMENABLED;");
        expect(strcmp(mm.mm, "ENABLED"), 0, "MM value");
        expect((int)mm.mm_replies, 1, "MM counted");
        feed(&mm, "MMQMX+ 160-6m\x1b[0m;");
        expect(strcmp(mm.mm, "QMX+ 160-6m"), 0, "MM value with a space and a plus, display code dropped");
        feed(&mm, "MMENABLED;");
        expect((int)mm.mm_replies, 3, "the same value again is counted again");
        feed(&mm, "MM;");
        expect(strcmp(mm.mm, ""), 0, "an empty MM value");
        feed(&mm, "?;");
        expect((int)mm.refusals, 1, "a refusal is counted");
        expect((int)mm.mm_replies, 4, "and is no MM reply");
        cat_reply_parser_reset(&mm);
        expect((int)mm.mm_replies, 4, "reset keeps the MM count");
        expect((int)mm.refusals, 1, "and the refusal count");
        feed(&mm, "FA00007074000;");
        expect((int)mm.mm_replies, 4, "another reply is no MM reply");
    }

    if (g_fails == 0) {
        printf("PASS: cat_reply_parser\n");
    }
    return g_fails == 0 ? 0 : 1;
}
