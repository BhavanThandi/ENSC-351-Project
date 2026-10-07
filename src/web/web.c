/*
 * web.c - Web and Streaming stub (owner: Joban)
 *
 * Placeholder loop: reads boxes from Vision and publishes default settings
 * (mode STOP) to Behaviour. Never publishes clicks.
 *
 * Also owns click-to-switch matching: working out which person a click on the
 * (lagging) video stream landed on.
 */
#include "web/web.h"

#include <stdio.h>

#include "common/module_thread.h"
#include "common/time_util.h"
#include "interfaces/vision_to_web.h"
#include "interfaces/web_to_behaviour.h"
#include "interfaces/web_to_vision.h"

#define WEB_RATE_HZ 30 /* placeholder; matches the camera frame rate */

#define WEB_DEFAULT_DISTANCE_M 1.5f
#define WEB_DEFAULT_PERSON_HEIGHT_M 1.7f

static web_io_t s_io;
static module_thread_t s_thread;

static void *web_loop(void *arg)
{
    (void)arg;

    periodic_timer_t timer;
    periodic_timer_init(&timer, WEB_RATE_HZ);

    uint32_t vision_seq = 0;

    web_to_behaviour_t settings = { 0 };
    settings.mode = WEB_MODE_STOP;
    settings.set_distance_m = WEB_DEFAULT_DISTANCE_M;
    settings.person_height_m = WEB_DEFAULT_PERSON_HEIGHT_M;

    while (module_thread_should_run(&s_thread)) {
        vision_to_web_t boxes;
        if (mailbox_read_latest(s_io.vision_in, &boxes, &vision_seq, NULL)) {
            // TODO(Joban): send boxes to connected browsers over the WebSocket (JSON format in docs/interfaces.md).
            // TODO(Joban): keep the last ~1-2 s of frames' boxes for click matching.
        }

        // TODO(Joban): serve src/web/static over HTTP; accept WebSocket connections.
        // TODO(Joban): hardware H.264 encode of the camera stream (separate thread).
        // TODO(Joban): on a click message, look up that frame's boxes; if the click is inside one,
        //              publish a web_to_vision_t with its ID to s_io.click_out.
        // TODO(Joban): on a mode/settings message, update settings.

        settings.timestamp_ns = time_now_ns();
        mailbox_publish(s_io.behaviour_out, &settings);

        periodic_timer_wait(&timer);
    }
    return NULL;
}

int web_init(const web_io_t *io)
{
    if (io == NULL || io->vision_in == NULL || io->click_out == NULL || io->behaviour_out == NULL) {
        fprintf(stderr, "[web] init: missing mailbox\n");
        return -1;
    }
    s_io = *io;

    // TODO(Joban): open the HTTP/WebSocket server socket and the video encoder.
    return 0;
}

int web_start(void)
{
    return module_thread_start(&s_thread, "web", web_loop, NULL, 0);
}

void web_stop(void)
{
    module_thread_stop(&s_thread);
}

void web_cleanup(void)
{
    // TODO(Joban): close sockets and the encoder.
    s_io = (web_io_t){ 0 };
}
