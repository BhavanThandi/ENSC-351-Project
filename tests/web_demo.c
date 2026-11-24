/*
 * web_demo.c - runs the real Web module (HTTP + WebSocket server on port 8080,
 * video encoder) against FAKE Vision boxes and a FAKE camera picture, and prints what
 * Web sends to Vision and Behaviour. For developing the webpage on the host.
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
 * Video: Web gets its picture through web_io_t.get_frame, like in `robot`, but here get_frame
 * draws a FAKE picture from the fake Vision's newest boxes: one filled "person" where each box is,
 * with the same frame number, so the page shows the boxes over matching shapes. The picture is
 * labelled SIMULATED and shows its frame number.
 * To watch a GStreamer test pattern instead, run with WEB_VIDEO_SOURCE=tcp and start, e.g.
 *   gst-launch-1.0 videotestsrc is-live=true ! video/x-raw,width=640,height=480,framerate=15/1 \
 *     ! videoconvert ! jpegenc ! multipartmux ! tcpserversink host=127.0.0.1 port=5000 sync=false
 */
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common/mailbox.h"
#include "common/time_util.h"
#include "fake.h"
#include "web/web.h"

static volatile sig_atomic_t s_quit = 0;

/* ---- the FAKE camera picture ----------------------------------------------- */

static mailbox_t *s_fake_boxes; /* where the fake Vision publishes vision_to_web_t */

static void fill_rect(uint8_t *rgb, int x0, int y0, int x1, int y1, uint8_t r, uint8_t g, uint8_t b)
{
    x0 = x0 < 0 ? 0 : x0;
    y0 = y0 < 0 ? 0 : y0;
    x1 = x1 > WEB_VIDEO_W ? WEB_VIDEO_W : x1;
    y1 = y1 > WEB_VIDEO_H ? WEB_VIDEO_H : y1;
    for (int y = y0; y < y1; y++) {
        uint8_t *p = rgb + ((size_t)y * WEB_VIDEO_W + (size_t)x0) * 3;
        for (int x = x0; x < x1; x++, p += 3) {
            p[0] = r;
            p[1] = g;
            p[2] = b;
        }
    }
}

/* 5x7 pixel letters, just the ones the label needs; bit 4 is the leftmost column. */
static const char GLYPH_CHARS[] = "SIMULATEDFR0123456789";
static const uint8_t GLYPHS[][7] = {
    { 0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E }, /* S */
    { 0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E }, /* I */
    { 0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11 }, /* M */
    { 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E }, /* U */
    { 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F }, /* L */
    { 0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 }, /* A */
    { 0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04 }, /* T */
    { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F }, /* E */
    { 0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E }, /* D */
    { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10 }, /* F */
    { 0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11 }, /* R */
    { 0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E }, /* 0 */
    { 0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E }, /* 1 */
    { 0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F }, /* 2 */
    { 0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E }, /* 3 */
    { 0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02 }, /* 4 */
    { 0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E }, /* 5 */
    { 0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E }, /* 6 */
    { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08 }, /* 7 */
    { 0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E }, /* 8 */
    { 0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C }, /* 9 */
};

static void draw_text(uint8_t *rgb, int x, int y, int scale, const char *text)
{
    for (; *text != '\0'; text++, x += 6 * scale) {
        const char *at = strchr(GLYPH_CHARS, *text);
        if (*text == ' ' || at == NULL) {
            continue;
        }
        const uint8_t *g = GLYPHS[at - GLYPH_CHARS];
        for (int row = 0; row < 7; row++) {
            for (int col = 0; col < 5; col++) {
                if (g[row] & (0x10 >> col)) {
                    fill_rect(rgb, x + col * scale, y + row * scale, x + (col + 1) * scale,
                              y + (row + 1) * scale, 255, 80, 255);
                }
            }
        }
    }
}

/* web_io_t.get_frame for the demo: the picture for the fake Vision's newest frame. */
static uint32_t demo_get_frame(uint8_t *rgb)
{
    vision_to_web_t v;
    uint32_t seq = 0; /* our own bookmark, always 0: we just want the newest boxes */
    if (!mailbox_read_latest(s_fake_boxes, &v, &seq, NULL) || v.frame == 0) {
        return 0; /* no fake Vision frame yet (0 means "none") */
    }

    /* a wall and a floor */
    for (int y = 0; y < WEB_VIDEO_H; y++) {
        uint8_t shade = (uint8_t)(y < WEB_VIDEO_H * 6 / 10 ? 150 - y / 4 : 70 + y / 8);
        fill_rect(rgb, 0, y, WEB_VIDEO_W, y + 1, shade, shade, (uint8_t)(shade + 10));
    }
    /* one person per box: head, shirt, trousers (the fake crops' colours for IDs 1-3) */
    static const uint8_t shirt[3][3] = { { 200, 30, 30 }, { 30, 120, 200 }, { 240, 200, 40 } };
    static const uint8_t trousers[3][3] = { { 30, 30, 60 }, { 90, 90, 90 }, { 20, 80, 30 } };
    for (uint32_t i = 0; i < v.count && i < MAX_PEOPLE; i++) {
        const person_box_t *b = &v.boxes[i];
        int x0 = (int)(b->x * WEB_VIDEO_W), x1 = (int)((b->x + b->w) * WEB_VIDEO_W);
        int y0 = (int)(b->y * WEB_VIDEO_H), y1 = (int)((b->y + b->h) * WEB_VIDEO_H);
        int head = (y1 - y0) / 6, waist = y0 + (y1 - y0) * 11 / 20, inset = (x1 - x0) / 4;
        int c = (b->id >= 1 && b->id <= 3) ? b->id - 1 : 0;
        fill_rect(rgb, x0 + inset, y0, x1 - inset, y0 + head, 230, 190, 160);
        fill_rect(rgb, x0, y0 + head, x1, waist, shirt[c][0], shirt[c][1], shirt[c][2]);
        fill_rect(rgb, x0 + 2, waist, x1 - 2, y1, trousers[c][0], trousers[c][1], trousers[c][2]);
    }

    char label[40];
    snprintf(label, sizeof(label), "FRAME %u", (unsigned)v.frame);
    draw_text(rgb, 10, 10, 3, "SIMULATED");
    draw_text(rgb, 10, WEB_VIDEO_H - 31, 3, label);
    return v.frame;
}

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
        .get_frame = demo_get_frame, /* FAKE picture drawn from the FAKE boxes */
    };
    s_fake_boxes = &mb_vision_to_web;
    if (web_init(&io) != 0 || web_start() != 0) {
        fprintf(stderr, "web failed to start\n");
        return 1;
    }
    fake_start(FAKE_VISION_TO_WEB, &mb_vision_to_web); /* FAKE boxes */
    /* ?demo makes the page label the boxes as simulated (see app.js) */
    printf("web_demo: the detections and the picture are SIMULATED. Open http://localhost:8080/?demo=1 (Ctrl+C to quit)\n");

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
