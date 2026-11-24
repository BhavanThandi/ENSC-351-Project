/*
 * test_web.c - checks the Web module's message handling without a network:
 * JSON settings (independent fields, validation), the heartbeat timestamp,
 * who may control the robot (token, view-only browsers, STOP for everyone), the controlling-browser
 * count that decides when to STOP, click -> person matching, and the choice of video source
 * (Vision's frames tagged with their real frame number, or GStreamer with WEB_VIDEO_SOURCE=tcp).
 */
#include <stdio.h>
#include <string.h>

#include "common/mailbox.h"
#include "common/time_util.h"
#include "interfaces/web_to_vision.h"
#include "web/web_internal.h"
#include "test_util.h"

#define TOKEN "correct-horse-battery"

/* The browser most tests talk through; fresh_controller() makes it a browser that has unlocked control. */
static web_conn_t g_ctl;

static void send_as(web_conn_t *conn, const char *json)
{
    web_handle_message(conn, json, strlen(json));
}

static void send_msg(const char *json)
{
    send_as(&g_ctl, json);
}

/* A new connection that presents the right token. */
static void make_controller(web_conn_t *conn)
{
    *conn = (web_conn_t){ 0 };
    web_client_opened();
    send_as(conn, "{\"type\":\"auth\",\"token\":\"" TOKEN "\"}");
    CHECK(conn->authed && conn->auth_reply == WEB_AUTH_OK);
}

/* A new connection that has not unlocked control (just watching). */
static void make_viewer(web_conn_t *conn)
{
    *conn = (web_conn_t){ 0 };
    web_client_opened();
}

static web_to_behaviour_t get(void)
{
    web_to_behaviour_t s;
    web_get_settings(&s);
    return s;
}

static void test_settings(void)
{
    send_msg("{\"type\":\"settings\",\"mode\":\"FOLLOW\",\"set_distance_m\":2.0,\"person_height_m\":1.8}");
    CHECK(get().mode == WEB_MODE_FOLLOW);
    CHECK(get().set_distance_m == 2.0f);
    CHECK(get().person_height_m == 1.8f);

    /* distance/height update with no mode, and the mode is left alone */
    send_msg("{\"type\":\"settings\",\"set_distance_m\":3,\"person_height_m\":1.6}");
    CHECK(get().mode == WEB_MODE_FOLLOW);
    CHECK(get().set_distance_m == 3.0f);
    CHECK(get().person_height_m == 1.6f);

    /* a non-string mode is ignored; numbers still apply */
    send_msg("{\"type\":\"settings\",\"mode\":5,\"set_distance_m\":2.5}");
    CHECK(get().mode == WEB_MODE_FOLLOW);
    CHECK(get().set_distance_m == 2.5f);

    /* an unknown mode string falls back to STOP; numbers still apply */
    send_msg("{\"type\":\"settings\",\"mode\":\"BOGUS\",\"person_height_m\":1.7}");
    CHECK(get().mode == WEB_MODE_STOP);
    CHECK(get().person_height_m == 1.7f);

    /* out-of-range and wrong-type values are rejected */
    send_msg("{\"type\":\"settings\",\"set_distance_m\":9.0,\"person_height_m\":0.1}");
    CHECK(get().set_distance_m == 2.5f);
    CHECK(get().person_height_m == 1.7f);
    send_msg("{\"type\":\"settings\",\"set_distance_m\":\"2\",\"person_height_m\":null}");
    CHECK(get().set_distance_m == 2.5f);
    CHECK(get().person_height_m == 1.7f);

    /* not settings / not JSON: no change */
    send_msg("{\"type\":\"click\",\"mode\":\"MANUAL\"}");
    CHECK(get().mode == WEB_MODE_STOP);
    send_msg("not json");
    send_msg("[1,2]");
    CHECK(get().mode == WEB_MODE_STOP);
}

static void test_heartbeat(void)
{
    uint64_t before = get().timestamp_ns;
    uint64_t t0 = time_now_ns();
    CHECK(before < t0); /* nothing has refreshed it since the last message above */

    send_msg("{\"type\":\"settings\",\"mode\":\"STOP\"}");
    CHECK(get().timestamp_ns >= t0);

    /* opening/closing connections alone must not look like a heartbeat */
    uint64_t t1 = get().timestamp_ns;
    web_conn_t viewer;
    make_viewer(&viewer);
    web_client_closed(&viewer);
    CHECK(get().timestamp_ns == t1);

    /* a browser that hasn't unlocked control isn't "the controlling browser": its messages,
     * even valid settings ones, must not make the robot look attended */
    make_viewer(&viewer);
    time_sleep_ms(5);
    send_as(&viewer, "{\"type\":\"settings\",\"mode\":\"STOP\"}");
    send_as(&viewer, "{\"type\":\"click\",\"frame\":1,\"x\":0.5,\"y\":0.5}");
    send_as(&viewer, "garbage");
    CHECK(get().timestamp_ns == t1);
    web_client_closed(&viewer);
}

static void test_client_count(void)
{
    /* g_ctl is the only controller so far: when it leaves, the robot stops */
    send_msg("{\"type\":\"settings\",\"mode\":\"FOLLOW\"}");
    CHECK(get().mode == WEB_MODE_FOLLOW);
    web_client_closed(&g_ctl);
    CHECK(get().mode == WEB_MODE_STOP);

    /* two controlling tabs: closing one keeps following, closing the last one stops */
    web_conn_t a, b;
    make_controller(&a);
    make_controller(&b);
    send_as(&a, "{\"type\":\"settings\",\"mode\":\"FOLLOW\"}");
    CHECK(get().mode == WEB_MODE_FOLLOW);
    web_client_closed(&a);
    CHECK(get().mode == WEB_MODE_FOLLOW);
    web_client_closed(&b);
    CHECK(get().mode == WEB_MODE_STOP);

    /* an extra close must not underflow anything */
    web_client_closed(&b);
    make_controller(&a);
    send_as(&a, "{\"type\":\"settings\",\"mode\":\"FOLLOW\"}");
    CHECK(get().mode == WEB_MODE_FOLLOW);

    /* a viewer coming and going doesn't affect the controller...  */
    web_conn_t v;
    make_viewer(&v);
    web_client_closed(&v);
    CHECK(get().mode == WEB_MODE_FOLLOW);

    /* ...and a viewer still being there doesn't keep the robot going once the controller has left */
    make_viewer(&v);
    web_client_closed(&a);
    CHECK(get().mode == WEB_MODE_STOP);
    web_client_closed(&v);
}

static void test_viewer_is_view_only(void)
{
    web_conn_t ctl, viewer;
    make_controller(&ctl);
    make_viewer(&viewer);
    send_as(&ctl, "{\"type\":\"settings\",\"mode\":\"FOLLOW\",\"set_distance_m\":2.0,\"person_height_m\":1.8}");
    CHECK(get().mode == WEB_MODE_FOLLOW);

    /* a viewer can't change the mode or the settings... */
    send_as(&viewer, "{\"type\":\"settings\",\"mode\":\"MANUAL\"}");
    send_as(&viewer, "{\"type\":\"settings\",\"mode\":\"FOLLOW\",\"set_distance_m\":4.5,\"person_height_m\":2.0}");
    send_as(&viewer, "{\"type\":\"settings\",\"set_distance_m\":0.6}");
    CHECK(get().mode == WEB_MODE_FOLLOW);
    CHECK(get().set_distance_m == 2.0f);
    CHECK(get().person_height_m == 1.8f);

    /* ...but STOP always works, from anyone, and carries no settings with it */
    send_as(&viewer, "{\"type\":\"settings\",\"mode\":\"STOP\",\"set_distance_m\":3.3}");
    CHECK(get().mode == WEB_MODE_STOP);
    CHECK(get().set_distance_m == 2.0f);

    /* an unknown mode from a viewer is not obeyed either (nothing gets "fallen back" to) */
    send_as(&ctl, "{\"type\":\"settings\",\"mode\":\"FOLLOW\"}");
    send_as(&viewer, "{\"type\":\"settings\",\"mode\":\"BOGUS\"}");
    CHECK(get().mode == WEB_MODE_FOLLOW);

    /* the controller is unaffected and can start again */
    send_as(&ctl, "{\"type\":\"settings\",\"mode\":\"MANUAL\"}");
    CHECK(get().mode == WEB_MODE_MANUAL);

    web_client_closed(&viewer);
    web_client_closed(&ctl);
    CHECK(get().mode == WEB_MODE_STOP);
}

static void test_auth(void)
{
    web_conn_t c;

    /* wrong, missing and non-string tokens are all refused, and unlock nothing */
    make_viewer(&c);
    send_as(&c, "{\"type\":\"auth\",\"token\":\"wrong-token-here\"}");
    CHECK(!c.authed && c.auth_reply == WEB_AUTH_REFUSED && c.auth_failures == 1);
    send_as(&c, "{\"type\":\"auth\"}");
    send_as(&c, "{\"type\":\"auth\",\"token\":12345678}");
    send_as(&c, "{\"type\":\"auth\",\"token\":null}");
    CHECK(!c.authed && c.auth_failures == 4 && !c.close_me);

    /* the fifth wrong token on one connection means hang up */
    send_as(&c, "{\"type\":\"auth\",\"token\":\"nope-nope-nope\"}");
    CHECK(c.close_me && !c.authed);
    web_client_closed(&c);

    /* the right token unlocks, is answered, and a repeat is harmless */
    web_conn_t d;
    make_controller(&d);
    send_as(&d, "{\"type\":\"auth\",\"token\":\"" TOKEN "\"}");
    CHECK(d.authed && d.auth_reply == WEB_AUTH_OK);
    web_client_closed(&d);
    CHECK(get().mode == WEB_MODE_STOP);

    /* a token is only exactly the token */
    make_viewer(&c);
    send_as(&c, "{\"type\":\"auth\",\"token\":\"" TOKEN "x\"}");
    send_as(&c, "{\"type\":\"auth\",\"token\":\"correct-horse-battery \"}");
    send_as(&c, "{\"type\":\"auth\",\"token\":\"CORRECT-HORSE-BATTERY\"}");
    CHECK(!c.authed);
    web_client_closed(&c);

    /* ten wrong tokens in a row, spread over several connections, lock unlocking for a while:
     * even the right token is refused until it passes */
    web_set_token_for_test(TOKEN);
    CHECK(!web_auth_locked_out());
    web_conn_t spread[3];
    for (int i = 0; i < 3; i++) {
        make_viewer(&spread[i]);
        for (int k = 0; k < (i < 2 ? 4 : 2); k++) {
            send_as(&spread[i], "{\"type\":\"auth\",\"token\":\"guess-guess-guess\"}");
        }
    }
    CHECK(web_auth_locked_out());
    web_conn_t late;
    make_viewer(&late);
    send_as(&late, "{\"type\":\"auth\",\"token\":\"" TOKEN "\"}");
    CHECK(!late.authed && late.auth_reply == WEB_AUTH_REFUSED);
    for (int i = 0; i < 3; i++) {
        web_client_closed(&spread[i]);
    }
    web_client_closed(&late);

    /* a right token in between resets the run of failures */
    web_set_token_for_test(TOKEN);
    web_conn_t e;
    make_viewer(&e);
    for (int k = 0; k < 4; k++) {
        send_as(&e, "{\"type\":\"auth\",\"token\":\"guess-guess-guess\"}");
    }
    make_controller(&d);
    CHECK(!web_auth_locked_out());
    web_client_closed(&d);
    web_client_closed(&e);

    /* no token configured at all: nobody can unlock, but STOP still works for everyone */
    web_set_token_for_test("");
    make_viewer(&c);
    send_as(&c, "{\"type\":\"auth\",\"token\":\"\"}");
    send_as(&c, "{\"type\":\"auth\",\"token\":\"anything-at-all\"}");
    CHECK(!c.authed);
    send_as(&c, "{\"type\":\"settings\",\"mode\":\"STOP\"}");
    CHECK(get().mode == WEB_MODE_STOP);
    web_client_closed(&c);
    web_set_token_for_test(TOKEN);
}

static void send_click(uint32_t frame, const char *xy)
{
    char msg[160];
    snprintf(msg, sizeof(msg), "{\"type\":\"click\",\"frame\":%u,%s}", (unsigned)frame, xy);
    send_msg(msg);
}

static void test_click_flow(void)
{
    mailbox_t vision, click, behaviour;
    CHECK(mailbox_init(&vision, sizeof(vision_to_web_t)) == 0);
    CHECK(mailbox_init(&click, sizeof(web_to_vision_t)) == 0);
    CHECK(mailbox_init(&behaviour, sizeof(web_to_behaviour_t)) == 0);
    web_io_t io = { .vision_in = &vision, .click_out = &click, .behaviour_out = &behaviour };
    CHECK(web_init_headless(&io) == 0);
    CHECK(web_init_headless(&(web_io_t){ 0 }) == -1);
    web_set_token_for_test(TOKEN);
    make_controller(&g_ctl);

    /* what Vision reported for frames 10 and 11 (person 4 walks to the right) */
    vision_to_web_t f10 = { .frame = 10, .target_id = 4, .count = 1 };
    f10.boxes[0] = (person_box_t){ .id = 4, .x = 0.10f, .y = 0.2f, .w = 0.2f, .h = 0.6f };
    vision_to_web_t f11 = f10;
    f11.frame = 11;
    f11.boxes[0].x = 0.50f;
    web_ingest_vision(&f10);
    web_ingest_vision(&f11);

    uint32_t seq = 0;
    web_to_vision_t got;
    CHECK(!mailbox_read_latest(&click, &got, &seq, NULL)); /* nothing clicked yet */

    /* click on empty space: dropped, nothing published */
    send_click(10, "\"x\":0.9,\"y\":0.5");
    CHECK(!mailbox_read_latest(&click, &got, &seq, NULL));

    /* click where person 4 is in frame 10 (the frame on screen), though they have moved on */
    send_click(10, "\"x\":0.2,\"y\":0.5");
    CHECK(mailbox_read_latest(&click, &got, &seq, NULL));
    CHECK(got.frame == 10 && got.person_id == 4);

    /* the same spot checked against the newest frame would have missed */
    send_click(11, "\"x\":0.2,\"y\":0.5");
    CHECK(!mailbox_read_latest(&click, &got, &seq, NULL));

    /* malformed / out-of-range clicks are ignored */
    send_click(10, "\"x\":\"0.2\",\"y\":0.5");
    send_click(10, "\"x\":2.0,\"y\":0.5");
    send_click(10, "\"x\":0.2");
    send_msg("{\"type\":\"click\",\"frame\":-3,\"x\":0.2,\"y\":0.5}");
    send_msg("{\"type\":\"click\",\"frame\":1.5,\"x\":0.2,\"y\":0.5}");
    CHECK(!mailbox_read_latest(&click, &got, &seq, NULL));

    /* a click is also a sign of life, and never changes the settings */
    CHECK(get().mode == WEB_MODE_STOP);
    CHECK(get().set_distance_m == 1.5f);

    /* Vision goes silent: its last boxes describe a scene that is gone, so clicks are dropped */
    CHECK(web_vision_fresh());
    time_sleep_ms(1100);
    CHECK(!web_vision_fresh());
    send_click(10, "\"x\":0.2,\"y\":0.5");
    CHECK(!mailbox_read_latest(&click, &got, &seq, NULL));

    /* ...and a new message from Vision makes it trustworthy again */
    web_ingest_vision(&f10);
    CHECK(web_vision_fresh());
    send_click(10, "\"x\":0.2,\"y\":0.5");
    CHECK(mailbox_read_latest(&click, &got, &seq, NULL));
    CHECK(got.person_id == 4);

    /* a browser that hasn't unlocked control can't click, however valid the click is */
    web_ingest_vision(&f10);
    web_conn_t viewer;
    make_viewer(&viewer);
    send_as(&viewer, "{\"type\":\"click\",\"frame\":10,\"x\":0.2,\"y\":0.5}");
    CHECK(!mailbox_read_latest(&click, &got, &seq, NULL));
    web_client_closed(&viewer);

    /* a fresh init forgets Vision: nothing has arrived yet, so nothing is fresh */
    web_client_closed(&g_ctl);
    CHECK(web_init_headless(&io) == 0);
    CHECK(!web_vision_fresh());

    mailbox_destroy(&vision);
    mailbox_destroy(&click);
    mailbox_destroy(&behaviour);
}

/* A fake Vision camera for test_video_source: always frame 77, a flat grey picture. */
static uint32_t fake_get_frame(uint8_t *rgb)
{
    memset(rgb, 128, WEB_VIDEO_RGB_BYTES);
    return 77;
}

static void test_video_source(void)
{
    mailbox_t vision, click, behaviour;
    CHECK(mailbox_init(&vision, sizeof(vision_to_web_t)) == 0);
    CHECK(mailbox_init(&click, sizeof(web_to_vision_t)) == 0);
    CHECK(mailbox_init(&behaviour, sizeof(web_to_behaviour_t)) == 0);
    web_io_t io = { .vision_in = &vision, .click_out = &click, .behaviour_out = &behaviour };

    /* which source: Vision's frames when there is get_frame, unless WEB_VIDEO_SOURCE=tcp */
    CHECK(web_init_headless(&io) == 0);
    CHECK(!web_video_uses_vision());
    io.get_frame = fake_get_frame;
    CHECK(web_init_headless(&io) == 0);
    CHECK(web_video_uses_vision());
    CHECK(setenv("WEB_VIDEO_SOURCE", "tcp", 1) == 0);
    CHECK(web_init_headless(&io) == 0);
    CHECK(!web_video_uses_vision());
    CHECK(setenv("WEB_VIDEO_SOURCE", "vision", 1) == 0);
    CHECK(web_init_headless(&io) == 0);
    CHECK(web_video_uses_vision());
    CHECK(setenv("WEB_VIDEO_SOURCE", "nonsense", 1) == 0); /* warned about, then ignored */
    CHECK(web_init_headless(&io) == 0);
    CHECK(web_video_uses_vision());
    CHECK(unsetenv("WEB_VIDEO_SOURCE") == 0);

    /* run it (no network) with no browser connected: the camera counts as live, but nothing is
     * encoded or queued */
    CHECK(web_init_headless(&io) == 0);
    vision_to_web_t boxes = { .frame = 80, .target_id = PERSON_ID_NONE };
    mailbox_publish(&vision, &boxes);
    CHECK(!web_video_live());
    CHECK(web_video_header_frame() == 0);
    CHECK(web_start() == 0);
    for (int waited = 0; waited < 2000 && !web_video_live(); waited += 10) {
        time_sleep_ms(10);
    }
    CHECK(web_video_live()); /* the status's "video" follows the Vision source, watched or not */
    time_sleep_ms(200);
    web_stop();
    CHECK(web_video_header_frame() == 0);
    CHECK(!web_video_live()); /* stopped */

    /* with a browser connected: Vision's boxes are at frame 80, but the picture is frame 77, and
     * the picture must carry 77, the frame it really is, not the newest boxes' number */
    web_conn_t viewer;
    make_viewer(&viewer); /* while the web thread is stopped: the client count is the web thread's */
    CHECK(web_start() == 0);
    for (int waited = 0; waited < 2000 && !web_video_live(); waited += 10) {
        time_sleep_ms(10);
    }
    time_sleep_ms(200); /* a few web loop ticks to queue the picture */
    web_stop();
    CHECK(web_video_header_frame() == 77);
    web_client_closed(&viewer);

    web_cleanup();
    mailbox_destroy(&vision);
    mailbox_destroy(&click);
    mailbox_destroy(&behaviour);
}

int main(void)
{
    /* the module needs its mailboxes for the click test only, but initialising it first
     * gives every test a clean start */
    mailbox_t vision, click, behaviour;
    CHECK(mailbox_init(&vision, sizeof(vision_to_web_t)) == 0);
    CHECK(mailbox_init(&click, sizeof(web_to_vision_t)) == 0);
    CHECK(mailbox_init(&behaviour, sizeof(web_to_behaviour_t)) == 0);
    web_io_t io = { .vision_in = &vision, .click_out = &click, .behaviour_out = &behaviour };
    CHECK(web_init_headless(&io) == 0);
    web_set_token_for_test(TOKEN);
    make_controller(&g_ctl);

    test_settings();
    test_heartbeat();
    test_client_count();
    test_viewer_is_view_only();
    test_auth();
    test_click_flow();
    mailbox_destroy(&vision);
    mailbox_destroy(&click);
    mailbox_destroy(&behaviour);
    test_video_source(); /* last: it starts and cleans up the module */
    printf("test_web: all checks passed\n");
    return 0;
}
