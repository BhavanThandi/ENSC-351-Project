/*
 * voice.c - Voice commands stub (owner: Noah)
 *
 * Placeholder loop: never hears anything, so never publishes.
 */
#include "voice/voice.h"

#include <stdio.h>

#include "common/module_thread.h"
#include "common/time_util.h"
#include "interfaces/voice_to_behaviour.h"

#define VOICE_RATE_HZ 20 /* placeholder: one 50 ms audio chunk per loop */

static voice_io_t s_io;
static module_thread_t s_thread;

static void *voice_loop(void *arg)
{
    (void)arg;

    periodic_timer_t timer;
    periodic_timer_init(&timer, VOICE_RATE_HZ);

    while (module_thread_should_run(&s_thread)) {
        // TODO(Noah): read a chunk of audio from the USB mic (ALSA).
        // TODO(Noah): filter motor noise and run the keyword spotter.
        // TODO(Noah): when a keyword is heard, publish a voice_to_behaviour_t to s_io.behaviour_out
        //             with time_now_ns(), the command and its confidence.

        periodic_timer_wait(&timer);
    }
    return NULL;
}

int voice_init(const voice_io_t *io)
{
    if (io == NULL || io->behaviour_out == NULL) {
        fprintf(stderr, "[voice] init: missing mailbox\n");
        return -1;
    }
    s_io = *io;

    // TODO(Noah): open the microphone and load the keyword-spotting model.
    return 0;
}

int voice_start(void)
{
    return module_thread_start(&s_thread, "voice", voice_loop, NULL, 0);
}

void voice_stop(void)
{
    module_thread_stop(&s_thread);
}

void voice_cleanup(void)
{
    // TODO(Noah): close the microphone, unload the model.
    s_io = (voice_io_t){ 0 };
}
