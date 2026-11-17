/*
 * web_demo.c - runs the real Web module (HTTP + WebSocket server on port 8080,
 * camera-stream reader) against FAKE Vision boxes, and prints what Web sends
 * to Vision and Behaviour. For developing the webpage on the host.
 *
 * Usage: web_demo [seconds [vision_seconds]]
 *        seconds        run this long (default 0 = until Ctrl+C)
 *        vision_seconds stop the FAKE Vision after this long, to see how the page copes with a
 *                       silent Vision (default 0 = never)
 *        run it from a folder that contains static/, e.g. `cd src/web`, because the page is
 *        served relative to the working directory (or use the folder `cmake --install` fills).
 *
 * It starts only the Web module and a FAKE Vision generator. It never starts Behaviour, Balance,
 * the controller or any motor; mode changes and clicks are only printed. Open the page with
 * ?demo=1 so it labels the boxes as simulated.
 *
 * Video: start a GStreamer test pattern first, e.g. on the host
 *   gst-launch-1.0 videotestsrc is-live=true ! video/x-raw,width=640,height=480,framerate=15/1 \
 *     ! videoconvert ! jpegenc ! multipartmux ! tcpserversink host=127.0.0.1 port=5000 sync=false
 * Boxes are fake (fake/fake_scene.c); the picture is whatever GStreamer sends.
 */
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

#include "common/mailbox.h"
#include "common/time_util.h"
#include "fake.h"
#include "web/web.h"

static volatile sig_atomic_t s_quit = 0;

static void on_signal(int sig)
{
    (void)sig;
    s_quit = 1;
}

int main(int argc, char **argv)
{
    double run_seconds = (argc > 1) ? atof(argv[1]) : 0.0;
    double vision_seconds = (argc > 2) ? atof(argv[2]) : 0.0;
    bool vision_running = true;

    struct sigaction sa = { 0 };
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    mailbox_t mb_vision_to_web, mb_web_to_vision, mb_web_to_behaviour;
    if (mailbox_init(&mb_vision_to_web, sizeof(vision_to_web_t)) != 0 ||
        mailbox_init(&mb_web_to_vision, sizeof(web_to_vision_t)) != 0 ||
        mailbox_init(&mb_web_to_behaviour, sizeof(web_to_behaviour_t)) != 0) {
        fprintf(stderr, "mailbox_init failed\n");
        return 1;
    }

    const web_io_t io = {
        .vision_in = &mb_vision_to_web,
        .click_out = &mb_web_to_vision,
        .behaviour_out = &mb_web_to_behaviour,
    };
    if (web_init(&io) != 0 || web_start() != 0) {
        fprintf(stderr, "web failed to start\n");
        return 1;
    }
    fake_start(FAKE_VISION_TO_WEB, &mb_vision_to_web); /* FAKE boxes */
    /* ?demo makes the page label the boxes as simulated (see app.js) */
    printf("web_demo: the detections are SIMULATED. Open http://localhost:8080/?demo=1 (Ctrl+C to quit)\n");

    uint32_t click_seq = 0, beh_seq = 0;
    web_to_behaviour_t last_beh = { 0 };
    uint64_t start = time_now_ns();
    while (!s_quit && (run_seconds <= 0.0 || (time_now_ns() - start) / 1e9 < run_seconds)) {
        web_to_vision_t click;
        if (mailbox_read_latest(&mb_web_to_vision, &click, &click_seq, NULL)) {
            printf("web_demo: Vision would get click: frame %u -> person %d\n",
                   (unsigned)click.frame, (int)click.person_id);
        }
        web_to_behaviour_t beh;
        uint64_t ts = 0;
        if (mailbox_read_latest(&mb_web_to_behaviour, &beh, &beh_seq, &ts) &&
            (beh.mode != last_beh.mode || beh.set_distance_m != last_beh.set_distance_m)) {
            printf("web_demo: Behaviour would get mode %s, distance %.2f m\n",
                   web_mode_name(beh.mode), (double)beh.set_distance_m);
            last_beh = beh;
        }
        if (vision_running && vision_seconds > 0.0 && (time_now_ns() - start) / 1e9 >= vision_seconds) {
            fake_stop_all(); /* only the fake Vision is running */
            vision_running = false;
            printf("web_demo: fake Vision stopped\n");
        }
        fflush(stdout);
        time_sleep_ms(50);
    }

    if (vision_running) {
        fake_stop_all();
    }
    web_stop();
    web_cleanup();
    mailbox_destroy(&mb_vision_to_web);
    mailbox_destroy(&mb_web_to_vision);
    mailbox_destroy(&mb_web_to_behaviour);
    return 0;
}
