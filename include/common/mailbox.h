/*
 * mailbox.h - thread-safe "latest value" mailbox.
 *
 * A mailbox holds the newest copy of one fixed-size struct. A producer thread
 * publishes into it; any number of consumer threads read from it. Publishing
 * overwrites the previous value, nothing is queued: a reader that falls behind
 * simply sees the newest data. That suits robot data (positions, commands,
 * status) where only the most recent value matters.
 *
 * Every reader keeps its own "last sequence number" bookmark, so several
 * threads can read the same mailbox independently and each one learns whether
 * something new arrived since *it* last looked.
 *
 * Usage:
 *     mailbox_t mb;
 *     mailbox_init(&mb, sizeof(vision_to_behaviour_t));
 *
 *     // producer thread
 *     vision_to_behaviour_t out = { ... };
 *     mailbox_publish(&mb, &out);
 *
 *     // consumer thread
 *     uint32_t last_seq = 0;
 *     vision_to_behaviour_t in;
 *     if (mailbox_read_latest(&mb, &in, &last_seq, NULL)) {
 *         // new data since last time
 *     }
 *
 *     mailbox_destroy(&mb);
 *
 * The mailbox copies bytes, so only put plain structs in it. A pointer inside a
 * struct is copied as a pointer: the memory it points to is not copied (see
 * vision_to_reid.h for how that is handled).
 */
#ifndef COMMON_MAILBOX_H
#define COMMON_MAILBOX_H

#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    pthread_mutex_t lock;
    void *data;            /* newest published value (msg_size bytes) */
    size_t msg_size;
    uint32_t seq;          /* 0 = nothing published yet, then 1, 2, 3, ... (skips 0 on wrap) */
    uint64_t timestamp_ns; /* time_now_ns() of the last publish */
} mailbox_t;

/* Set up a mailbox for messages of msg_size bytes. Returns 0 on success, -1 on failure. */
int mailbox_init(mailbox_t *mb, size_t msg_size);

/* Copy msg (msg_size bytes) into the mailbox, replacing the previous value. */
void mailbox_publish(mailbox_t *mb, const void *msg);

/*
 * Copy the newest value into out (msg_size bytes).
 *
 * last_seq:     in/out, the caller's own bookmark. Start it at 0 and keep it
 *               between calls.
 * timestamp_ns: optional out (may be NULL): when the copied value was published.
 *               Use it to check for stale data.
 *
 * Returns true if a value was published since the caller's last read.
 * Returns false if not; out still receives the newest value (unchanged since last time).
 * If nothing has ever been published, out is left untouched and false is returned.
 */
bool mailbox_read_latest(mailbox_t *mb, void *out, uint32_t *last_seq, uint64_t *timestamp_ns);

/* Free the mailbox. No thread may use it afterwards. */
void mailbox_destroy(mailbox_t *mb);

#endif /* COMMON_MAILBOX_H */
