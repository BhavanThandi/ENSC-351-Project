/*
 * reid.c - Re-identification stub (owner: Noah)
 *
 * Placeholder loop: reads Vision's crops and never reports a match.
 */
#include "reid/reid.h"

#include <stdio.h>

#include "common/module_thread.h"
#include "common/time_util.h"
#include "interfaces/reid_to_vision.h"
#include "interfaces/vision_to_reid.h"

#define REID_RATE_HZ 10 /* placeholder */

static reid_io_t s_io;
static module_thread_t s_thread;

static void *reid_loop(void *arg)
{
    (void)arg;

    periodic_timer_t timer;
    periodic_timer_init(&timer, REID_RATE_HZ);

    uint32_t vision_seq = 0;

    while (module_thread_should_run(&s_thread)) {
        vision_to_reid_t people;
        if (mailbox_read_latest(s_io.vision_in, &people, &vision_seq, NULL)) {
            // TODO(Noah): copy the crops you need right away (Vision reuses the buffers,
            //             see vision_to_reid.h).
            // TODO(Noah): when the target is tracked confidently, update its signature slowly
            //             (upper/lower-body colour histograms first, embedding model later).
            // TODO(Noah): when the target is lost, compare each new person against the signature
            //             and publish a reid_to_vision_t per comparison to s_io.vision_out.
        }

        periodic_timer_wait(&timer);
    }
    return NULL;
}

int reid_init(const reid_io_t *io)
{
    if (io == NULL || io->vision_in == NULL || io->vision_out == NULL) {
        fprintf(stderr, "[reid] init: missing mailbox\n");
        return -1;
    }
    s_io = *io;

    // TODO(Noah): load the embedding model on the accelerator.
    return 0;
}

int reid_start(void)
{
    return module_thread_start(&s_thread, "reid", reid_loop, NULL, 0);
}

void reid_stop(void)
{
    module_thread_stop(&s_thread);
}

void reid_cleanup(void)
{
    // TODO(Noah): unload the model, free stored signatures.
    s_io = (reid_io_t){ 0 };
}
