#include "heard_reply.h"

#include <cctype>
#include <cstdio>
#include <cstring>

#include "decode_fields.h"

bool heard_reply_line(const HeardRecord* record, const char* mycall_up, UiRxLine* out)
{
    if (!record || !out || (record->flags & kHeardTx)) {
        return false;
    }
    RxDecodeEntry split = {};
    std::snprintf(split.text, sizeof(split.text), "%s", record->text);
    decode_fields_fill(&split);

    // The call it is addressed to, as the decoder compares it: no <>, upper case.
    char to[RX_FIELD_MAX];
    const char* p = split.field1;
    if (*p == '<') {
        ++p;
    }
    size_t len = std::strlen(p);
    if (len > 0 && p[len - 1] == '>') {
        --len;
    }
    if (len >= sizeof(to)) {
        len = sizeof(to) - 1;
    }
    for (size_t i = 0; i < len; ++i) {
        to[i] = static_cast<char>(std::toupper(static_cast<unsigned char>(p[i])));
    }
    to[len] = '\0';

    UiRxLine line;
    line.text = split.text;
    line.field1 = split.field1;
    line.field2 = split.field2;
    line.field3 = split.field3;
    line.snr = record->snr;
    line.offset_hz = record->offset_hz;
    line.slot_id = (record->flags & kHeardOddSlot) ? 1 : 0;
    line.is_cq = (record->flags & kHeardCq) != 0;
    line.is_to_me = mycall_up && mycall_up[0] != '\0' && std::strcmp(to, mycall_up) == 0;
    line.is_recent_qso = false;
    line.channel.dial_hz = record->dial_hz;
    line.channel.mode = record->slot_len_ds == 75 ? RxMode::FT4 : RxMode::FT8;
    *out = line;
    return true;
}
