#pragma once

// What the main loop does with a slot's decodes addressed to us (decode_pipeline_apply();
// docs/architecture/autoseq.md, Where entries come from).
//
// They reach the queue on any channel the station listens to, whether or not a transmission is on the air: a
// slot our transmission overlaps is never decoded (decode.md, Deaf by overlap), so a decode applied while keyed
// was heard before the key went down, on a channel whose decode finished after it. With several channels that
// is the usual case for an answer on a channel other than the one transmitting, and holding it back left the
// station that answered uncalled (on the air, 2026-12-25). The queue takes a decode mid-transmission as it
// takes a tap: the entry on the air is advanced by its own tick, wherever the sort moved it.
//
// Arming waits for the transmission's tick, which arms from the queue as it then stands.
struct ToMeGate {
    bool queue;  // hand the decodes to autoseq_on_decodes()
    bool arm;    // arm the next transmission from the queue
};

inline ToMeGate to_me_gate(bool listened, bool keyed) {
    return {listened, listened && !keyed};
}
