#pragma once
// Listen's own task (docs/architecture/listen.md): a stream of I/Q from whichever radio has it into waterfall rows
// and one sideband's audio (components/listen_dsp), sent to the sidekick. A radio's transport gives it a source to
// read and says when its stream begins and ends; what is wanted of it is written by the main loop.
#include <stddef.h>
#include <stdint.h>

#include "porta_proto.h"

// The most frames one read is asked for: the HL2's eight packets of 126.
constexpr int kListenReadFramesMax = 1008;

// Where the I/Q comes from while a stream runs.
struct ListenSource {
    bool negate_q;
    // Up to max_frames frames (I then Q, each ±1) into iq, waiting 100 to 200 ms for any; how many came.
    size_t (*read)(float* iq, size_t max_frames);
    // Bytes read ahead of the task, for its log line; may be null.
    size_t (*waiting)(void);
};

// Creates the task, once. False when it could not be.
bool listen_task_start(void);

// What is wanted; the main loop is its one writer. A want the same as the last changes nothing.
void listen_task_want(const porta_listen_t* want);
// Reads it, with the count of its changes.
uint32_t listen_task_wanted(porta_listen_t* out);
uint32_t listen_task_seq(void);

// From the transport's stream: `source` is now giving Listen's I/Q, or no longer is. Each stream is a new one to
// the page (PORTA_LISTEN_STATUS's gen).
void listen_task_stream_began(const ListenSource* source, int lna_db);
void listen_task_stream_ended(void);
// And what the stream noticed, for the status the page shows.
void listen_task_note_lost(uint32_t packets);
void listen_task_note_clipped(int64_t at_us);
void listen_task_set_lna_db(int lna_db);
