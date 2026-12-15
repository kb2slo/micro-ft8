// Our message packing, channel coding and unpacking against WSJT-X's, bit for bit (ft8code_golden/).
//
// The decode tests cannot catch a packing fault: our decoder and our encoder share ft8_lib's message code and
// would agree on a wrong answer. ft8code and ft4code are WSJT-X's own reference for what a message is on the
// air, so their output, committed as ft8code_golden/ft8code.txt with the WSJT-X version that wrote it, is the
// truth here. No WSJT-X at test time.
//
// Sent: for each message we send, the 77 source-encoded bits ftx_message_encode() makes, and the tones
// ft8_encode() or ft4_encode() makes of them, which cover the CRC, the parity bits, the Gray map, the sync and
// FT4's scrambling. Received: for every message, what ftx_message_decode() makes of WSJT-X's 77 bits, against
// what WSJT-X unpacks them to.
//
// A message where we differ from WSJT-X is listed in kExceptions with what we do instead and what it costs;
// anything else that differs fails, and so does a listed message that has come to match.

#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "callsign_hashtable.h"

extern "C" {
#include "ft8/constants.h"
#include "ft8/encode.h"
}

namespace {

enum class Sent {
    Matches,
    Refused,  // ftx_message_encode() fails: nothing goes out
    Differs,  // other bits go out
};

enum class Received {
    Matches,
    Differs,  // WSJT-X's bits unpack to other text here, or to none
};

struct Exception {
    const char* text;  // ours; for a message we only receive, WSJT-X's
    Sent sent;
    Received received;
    const char* why;
};

// Every one of these is ft8_lib's, in the pinned fork (docs/architecture/ft8_lib.md), and none is a decision:
// each stands until the fork is fixed or the difference is decided on and recorded there. "WSJT-X reads ours"
// is jt9 3.0.0-rc1 on the audio ft8code_golden/ours_wav.cpp writes (2026-12-14); the test cannot check it.
constexpr const char* kRr73 =
    "RR73 goes out as report code 3; WSJT-X sends it as the grid RR73. WSJT-X reads ours as RR73, as we read "
    "its, but its a-priori decoding looks for the bits WSJT-X sends, so ours gets no help from it at the far end";
constexpr const char* kSpecialPrefix =
    "a 3DA0 or 3X call goes out as a standard call (3DA0 as 3D0, 3X as Q, the protocol paper's rule) with its "
    "grid or report; WSJT-X takes neither as standard and sends a type 4 CQ with no grid, or free text. WSJT-X "
    "reads ours as 3D0XYZ, so a 3DA0 station sees another call than its own";
constexpr const char* kCompoundGrid =
    "we send our grid to a nonstandard call; WSJT-X sends none. A standard message either way, and WSJT-X "
    "reads ours";
constexpr const char* kCompoundSignoff =
    "a sign-off with a nonstandard call goes out as a standard message with that call hashed; WSJT-X sends type "
    "4, the nonstandard call in full and the standard one hashed, so a listener who never heard the call reads it";
constexpr const char* kCompoundCq =
    "type 4 as WSJT-X's, but for its 12-bit hash field, which WSJT-X fills and we leave 0; a CQ carries no "
    "hashed call, so nothing reads it";
constexpr const char* kNoSlashCq =
    "a nonstandard call with no slash goes out hashed in a standard CQ; WSJT-X sends type 4 with the call in "
    "full, and decodes nothing from ours. A station with such a call cannot call CQ";
constexpr const char* kFreeTextPad =
    "free text shorter than 13 characters is padded on the other side from WSJT-X's; each reads the other's";
constexpr const char* kFreeTextLong =
    "free text over 13 characters is refused; WSJT-X sends the first 13";
constexpr const char* kFieldDay =
    "the ARRL section unpacks as the next one in the list: ours counts sections from 0, WSJT-X from 1";
constexpr const char* kNotUnpacked =
    "ARRL RTTY Roundup (type 3) and EU VHF contest (type 5) exchanges are not unpacked: the decode is dropped";
constexpr const char* kDxpedition =
    "DXpedition mode (type 0.1) unpacks to calls nobody sent: ours reads the hash and report first, WSJT-X "
    "puts the two calls first";

const Exception kExceptions[] = {
    {"K1ABC W9XYZ RR73", Sent::Differs, Received::Matches, kRr73},
    {"K1ABC/R W9XYZ RR73", Sent::Differs, Received::Matches, kRr73},
    {"PA9XYZ G4ABC/P RR73", Sent::Differs, Received::Matches, kRr73},
    {"CQ 3DA0XYZ KG53", Sent::Differs, Received::Matches, kSpecialPrefix},
    {"CQ 3XA1ABC IJ39", Sent::Differs, Received::Matches, kSpecialPrefix},
    {"3DA0XYZ K1ABC -11", Sent::Differs, Received::Matches, kSpecialPrefix},
    {"PJ4/K1ABC W9XYZ EN37", Sent::Differs, Received::Matches, kCompoundGrid},
    {"YW18FIFA KA1ABC FN42", Sent::Differs, Received::Matches, kCompoundGrid},
    {"PJ4/K1ABC W9XYZ RR73", Sent::Differs, Received::Matches, kCompoundSignoff},
    {"PJ4/K1ABC W9XYZ 73", Sent::Differs, Received::Matches, kCompoundSignoff},
    {"W9XYZ PJ4/K1ABC RR73", Sent::Differs, Received::Matches, kCompoundSignoff},
    {"W9XYZ PJ4/K1ABC 73", Sent::Differs, Received::Matches, kCompoundSignoff},
    {"YW18FIFA KA1ABC 73", Sent::Differs, Received::Matches, kCompoundSignoff},
    {"KA1ABC YW18FIFA RR73", Sent::Differs, Received::Matches, kCompoundSignoff},
    {"CQ PJ4/K1ABC FN42", Sent::Differs, Received::Matches, kCompoundCq},
    {"CQ KH1/KH7Z FN42", Sent::Differs, Received::Matches, kCompoundCq},
    {"CQ YW18FIFA FK60", Sent::Differs, Received::Matches, kNoSlashCq},
    {"73 GL", Sent::Differs, Received::Matches, kFreeTextPad},
    {"ABCDEFGHIJKLMN", Sent::Refused, Received::Matches, kFreeTextLong},
    {"K1ABC W9XYZ 6A WI", Sent::Matches, Received::Differs, kFieldDay},
    {"W9XYZ K1ABC R 17B EMA", Sent::Matches, Received::Differs, kFieldDay},
    {"K1ABC W9XYZ 579 WI", Sent::Matches, Received::Differs, kNotUnpacked},
    {"W9XYZ K1ABC R 589 MA", Sent::Matches, Received::Differs, kNotUnpacked},
    {"TU; KA0DEF K1ABC R 569 MA", Sent::Matches, Received::Differs, kNotUnpacked},
    {"KA1ABC G3AAA 529 0013", Sent::Matches, Received::Differs, kNotUnpacked},
    {"TU; G3AAA K1ABC R 559 MA", Sent::Matches, Received::Differs, kNotUnpacked},
    {"<PA9XYZ> <G4ABC/P> 570123 IO91NP", Sent::Matches, Received::Differs, kNotUnpacked},
    {"<G4ABC/P> <PA9XYZ> R 580071 JO22DB", Sent::Matches, Received::Differs, kNotUnpacked},
    {"K1ABC RR73; W9XYZ <KH1/KH7Z> -08", Sent::Matches, Received::Differs, kDxpedition},
};

const Exception* exception_for(const std::string& text)
{
    for (const Exception& e : kExceptions) {
        if (text == e.text) {
            return &e;
        }
    }
    return nullptr;
}

std::string payload_bits(const ftx_message_t& msg)
{
    std::string bits;
    for (int i = 0; i < 77; ++i) {
        bits += (msg.payload[i / 8] & (0x80 >> (i % 8))) ? '1' : '0';
    }
    return bits;
}

std::vector<std::string> split(const std::string& line, char separator)
{
    std::vector<std::string> fields;
    std::stringstream stream(line);
    std::string field;
    while (std::getline(stream, field, separator)) {
        fields.push_back(field);
    }
    return fields;
}

// WSJT-X knows the calls it prints in angle brackets: it was handed them. So that our unpacking can print them
// too, each goes into the hash table first, by packing a message that carries it.
void learn_bracketed_calls(const std::string& wsjtx)
{
    for (const std::string& word : split(wsjtx, ' ')) {
        if (word.size() > 2 && word.front() == '<' && word.back() == '>') {
            ftx_message_t scratch;
            ftx_message_encode(&scratch, &hash_if, (word.substr(1, word.size() - 2) + " K1ABC").c_str());
        }
    }
}

const char* sent_name(Sent s)
{
    switch (s) {
        case Sent::Matches:
            return "matches";
        case Sent::Refused:
            return "is refused";
        case Sent::Differs:
            return "differs";
    }
    return "?";
}

}  // namespace

int main()
{
    std::ifstream golden(GOLDEN_FILE);
    if (!golden) {
        printf("cannot open %s\n", GOLDEN_FILE);
        return 1;
    }
    const size_t n_exceptions = sizeof kExceptions / sizeof kExceptions[0];
    std::vector<bool> exception_met(n_exceptions, false);
    int rows = 0, failed = 0, sent_rows = 0, sent_same = 0, received_same = 0;
    std::string line;
    while (std::getline(golden, line)) {
        if (line.empty() || line[0] == '#') {
            continue;
        }
        const std::vector<std::string> f = split(line, '\t');
        if (f.size() != 7) {
            printf("FAIL  malformed row: %s\n", line.c_str());
            ++failed;
            continue;
        }
        const char* mode = f[0].c_str();
        const bool ft4 = f[0] == "FT4";
        const bool we_send = f[1] != "-";
        const std::string& ours = we_send ? f[1] : f[2];
        const std::string& wsjtx_decoded = f[3];
        const std::string& want_payload = f[5];
        const std::string& want_tones = f[6];
        ++rows;

        const Exception* e = exception_for(ours);
        if (e) {
            exception_met[e - kExceptions] = true;
        }
        const Sent want_sent = e ? e->sent : Sent::Matches;
        const Received want_received = e ? e->received : Received::Matches;

        if (we_send) {
            ++sent_rows;
            hashtable_init();
            ftx_message_t msg;
            const ftx_message_rc_t rc = ftx_message_encode(&msg, &hash_if, ours.c_str());
            std::string got_payload, got_tones;
            if (rc == FTX_MESSAGE_RC_OK) {
                got_payload = payload_bits(msg);
                uint8_t tones[FT4_NN];
                if (ft4) {
                    ft4_encode(msg.payload, tones);
                } else {
                    ft8_encode(msg.payload, tones);
                }
                for (int i = 0; i < (ft4 ? FT4_NN : FT8_NN); ++i) {
                    got_tones += static_cast<char>('0' + tones[i]);
                }
            }
            const Sent got = rc != FTX_MESSAGE_RC_OK ? Sent::Refused
                             : (got_payload == want_payload && got_tones == want_tones) ? Sent::Matches
                                                                                        : Sent::Differs;
            sent_same += got == Sent::Matches;
            if (got != want_sent) {
                ++failed;
                printf("FAIL  sent %s \"%s\": %s, expected: %s. WSJT-X sends %s \"%s\"\n", mode, ours.c_str(),
                       sent_name(got), sent_name(want_sent), f[4].c_str(), f[2].c_str());
                if (got == Sent::Differs) {
                    char ours_text[64] = "";
                    ftx_message_offsets_t ours_offsets;
                    ftx_message_decode(&msg, &hash_if, ours_text, &ours_offsets);
                    printf("      ours unpacks to \"%s\"\n", ours_text);
                    printf("      ours  %s %s\n      wsjtx %s %s\n", got_payload.c_str(),
                           got_payload == want_payload ? got_tones.c_str() : "", want_payload.c_str(),
                           got_payload == want_payload ? want_tones.c_str() : "");
                }
            }
        }

        hashtable_init();
        learn_bracketed_calls(f[2]);
        ftx_message_t heard;
        memset(&heard, 0, sizeof heard);
        for (int i = 0; i < 77; ++i) {
            if (want_payload[i] == '1') {
                heard.payload[i / 8] |= static_cast<uint8_t>(0x80 >> (i % 8));
            }
        }
        char text[64] = "";
        ftx_message_offsets_t offsets;
        const ftx_message_rc_t rc = ftx_message_decode(&heard, &hash_if, text, &offsets);
        const Received got = (rc == FTX_MESSAGE_RC_OK && wsjtx_decoded == text) ? Received::Matches : Received::Differs;
        received_same += got == Received::Matches;
        if (got != want_received) {
            ++failed;
            printf("FAIL  received %s %s: ours \"%s\"%s, WSJT-X \"%s\"; expected to %s\n", mode, f[4].c_str(), text,
                   rc == FTX_MESSAGE_RC_OK ? "" : " (refused)", wsjtx_decoded.c_str(),
                   want_received == Received::Matches ? "match" : "differ");
        }
    }
    for (size_t i = 0; i < n_exceptions; ++i) {
        if (!exception_met[i]) {
            printf("FAIL  kExceptions lists \"%s\", which is not in the golden file\n", kExceptions[i].text);
            ++failed;
        }
    }
    if (failed == 0) {
        const char* last = nullptr;
        for (const Exception& e : kExceptions) {
            if (e.why != last) {
                printf("differs: %s\n", e.why);
                last = e.why;
            }
        }
    }
    printf("%d rows. Sent: %d of %d as WSJT-X sends them. Received: %d of %d as WSJT-X reads them. %d failed\n", rows,
           sent_same, sent_rows, received_same, rows, failed);
    return failed == 0 && rows > 0 ? 0 : 1;
}
