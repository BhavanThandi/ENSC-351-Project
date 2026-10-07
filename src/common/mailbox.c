#include "common/mailbox.h"

#include <stdlib.h>
#include <string.h>

#include "common/time_util.h"

int mailbox_init(mailbox_t *mb, size_t msg_size)
{
    if (mb == NULL || msg_size == 0) {
        return -1;
    }

    mb->data = calloc(1, msg_size);
    if (mb->data == NULL) {
        return -1;
    }
    if (pthread_mutex_init(&mb->lock, NULL) != 0) {
        free(mb->data);
        mb->data = NULL;
        return -1;
    }

    mb->msg_size = msg_size;
    mb->seq = 0;
    mb->timestamp_ns = 0;
    return 0;
}

void mailbox_publish(mailbox_t *mb, const void *msg)
{
    uint64_t now = time_now_ns();

    pthread_mutex_lock(&mb->lock);
    memcpy(mb->data, msg, mb->msg_size);
    mb->timestamp_ns = now;
    mb->seq++;
    if (mb->seq == 0) {
        mb->seq = 1; /* 0 means "never published", so skip it on wrap-around */
    }
    pthread_mutex_unlock(&mb->lock);
}

bool mailbox_read_latest(mailbox_t *mb, void *out, uint32_t *last_seq, uint64_t *timestamp_ns)
{
    bool is_new = false;

    pthread_mutex_lock(&mb->lock);
    if (mb->seq != 0) {
        memcpy(out, mb->data, mb->msg_size);
        if (timestamp_ns != NULL) {
            *timestamp_ns = mb->timestamp_ns;
        }
        is_new = (mb->seq != *last_seq);
        *last_seq = mb->seq;
    }
    pthread_mutex_unlock(&mb->lock);

    return is_new;
}

void mailbox_destroy(mailbox_t *mb)
{
    if (mb == NULL || mb->data == NULL) {
        return;
    }
    pthread_mutex_destroy(&mb->lock);
    free(mb->data);
    mb->data = NULL;
    mb->msg_size = 0;
}
