/* One thread that runs operations in the order in which other threads record them.
 *
 * WindowServer encodes a whole desktop update on its main thread. The Metal driver records the calls here and a
 * second core does the work, so the main thread is free for the next update sooner.
 *
 * Any thread may record. mf_stream_begin() returns room for an operation's data and mf_stream_end() hands it over;
 * between the two no other thread can record. Operations run one at a time under mf_stream_lock(), which other
 * threads take to look at state that the operations change. */
#ifndef MF_STREAM_H
#define MF_STREAM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct mf_stream_op {
   uint32_t bytes;      /* with this header */
   uint32_t kind;       /* not 0 */
   void *object;
   uint8_t data[];      /* aligned to 16 bytes */
};

/* Starts the thread once. false: it cannot run, nothing may be recorded.
 * run() returns whether the operation is done. If not, it is called again soon, and what follows waits. */
bool mf_stream_start(bool (*run)(const struct mf_stream_op *op));

/* For run(): the next recorded operation after this one, NULL if there is none yet. */
const struct mf_stream_op *mf_stream_next(const struct mf_stream_op *op);
/* For run(): some thread waits for this operation or a later one. */
bool mf_stream_awaited(void);

/* NULL: too large to record. Nothing is locked then. */
void *mf_stream_begin(uint32_t kind, void *object, size_t bytes);
/* wake: the operation is worth waking the thread for. Others wait for the next one that is, or for a thread that
 * waits for them. */
void mf_stream_end(bool wake);

/* What has been recorded so far, for mf_stream_wait(). */
uint64_t mf_stream_position(void);
/* Until everything up to a position has run. Returns at once on the stream's own thread. */
void mf_stream_wait(uint64_t position);
void mf_stream_drain(void);

bool mf_stream_here(void);   /* on the stream's own thread */
void mf_stream_lock(void);   /* no effect on the stream's own thread, which holds it while an operation runs */
void mf_stream_unlock(void);

#endif
