#pragma once

#include "decode_types.h"
#include "heard_ring.h"

// The decode a reply names, rebuilt from its record in the heard ring (docs/architecture/decode.md, The heard
// ring): a decode's id is its record's seq, so every decode the ring still holds can be answered, and nothing
// else is kept for a reply. The fields are split from the text as the decoder splits them
// (decode_fields_fill()), the channel is the record's dial and mode, and the slot's parity is the record's own
// (kHeardOddSlot). `mycall_up` (upper case; empty matches nothing) says whether it was addressed to us.
// is_recent_qso is left false: it is what the log holds now, which the caller knows.
// False, and *out untouched, for no record or for one of the station's own transmissions.
bool heard_reply_line(const HeardRecord* record, const char* mycall_up, UiRxLine* out);
