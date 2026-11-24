/*
 * web.c - Web and Streaming module (owner: Joban)
 *
 * Runs the HTTP + WebSocket server (src/web/static is the webpage), applies the
 * mode/settings messages from the browser and publishes them to Behaviour, forwards
 * Vision's boxes, a status summary and the camera's JPEG frames (encoded from Vision's
 * frames by vision_video.c, or read from GStreamer by video_stream.c; see web.h) to every
 * browser, and matches clicks on the video to people (click_match.c) for Vision.
 */
#include "web/web.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <libwebsockets.h>
#include <json-c/json.h>

#include "common/module_thread.h"
#include "common/time_util.h"
#include "interfaces/vision_to_web.h"
#include "interfaces/web_to_behaviour.h"
#include "interfaces/web_to_vision.h"
#include "web/click_match.h"
#include "web/jpeg_encode.h"
#include "web/mjpeg_parser.h"
#include "web/video_stream.h"
#include "web/vision_video.h"
#include "web/web_auth.h"
#include "web/web_internal.h"
#include "web/web_messages.h"

#define WEB_PORT 8080

static struct lws_context *web_context = NULL;
static web_to_behaviour_t s_settings;
static int s_client_count = 0;     /* open WebSocket connections; only touched from the web thread */
static int s_controller_count = 0; /* of those, the ones that have unlocked control with the token */

/*
 * Who may control the robot. Anyone may watch (boxes, status, video) and anyone may send STOP,
 * because stopping is always the safe direction. Mode / settings / click messages are only
 * obeyed from a connection that has presented the control token, and only those connections
 * count as "a browser is still there" for the heartbeat and the stop-when-the-last-one-leaves rule.
 */
#define WEB_MAX_CLIENTS 8             /* simultaneous WebSocket connections */
#define WEB_AUTH_MAX_FAILURES 5       /* wrong tokens on one connection before it is closed */
#define WEB_AUTH_LOCKOUT_AFTER 10     /* wrong tokens, from anyone, in a row before a lockout... */
#define WEB_AUTH_LOCKOUT_NS 30000000000ull /* ...of this long (no unlocking, even with the right token) */

static char s_token[WEB_TOKEN_MAX_LEN + 1];
static int s_auth_failures_in_a_row = 0;
static uint64_t s_auth_locked_until_ns = 0;

static web_io_t s_io;
static module_thread_t s_thread;

/* What Vision last told us, and the recent boxes for click matching. */
static box_history_t s_history;
static uint32_t s_latest_vision_frame = 0;
static int32_t s_target_id = PERSON_ID_NONE;
static uint64_t s_vision_time_ns = 0; /* when boxes last arrived; 0 = never */
/* Vision publishes every frame. If nothing has arrived for this long it has stopped or hung, and
 * the boxes we hold describe a scene that is gone. */
#define VISION_STALE_NS 1000000000ull
/* The unlocked page sends settings every 500 ms. A browser whose connection dies without closing
 * (cable pulled, laptop asleep) never triggers CLOSED, so if that heartbeat stops for this long,
 * fall back to STOP instead of publishing FOLLOW/MANUAL forever. */
#define WEB_HEARTBEAT_TIMEOUT_NS 2000000000ull

/*
 * Messages pushed to the browsers. Each kind keeps only its newest value plus a
 * sequence number; every connection remembers the last sequence it was sent, so
 * a slow browser skips old frames instead of falling behind. All of this is
 * touched only by the web thread (the same one that runs lws_service).
 */
#define TEXT_MSG_MAX 1536
/* Neither video source delivers anything larger: the parser drops bigger GStreamer frames and the
 * Vision encoder refuses to write past this many bytes. */
#define VIDEO_MAX_JPEG MJPEG_MAX_FRAME_BYTES
#define VIDEO_HEADER_BYTES 4 /* big-endian Vision frame number in front of the JPEG */

typedef struct {
    unsigned char buf[LWS_PRE + TEXT_MSG_MAX];
    size_t len;
    uint32_t seq; /* 0 = nothing to send yet */
} text_msg_t;

static text_msg_t s_boxes_msg;
static text_msg_t s_status_msg;
static unsigned char *s_video_buf = NULL; /* LWS_PRE + header + JPEG */
static size_t s_video_len = 0;            /* header + JPEG bytes (not counting LWS_PRE) */
static uint32_t s_video_seq = 0;
static uint32_t s_video_src_seq = 0;      /* last frame taken from the video source */
static bool s_video_from_vision = false;  /* source: vision_video (true) or video_stream (false) */
static bool s_news = false;               /* something new was queued since browsers were last woken */

bool web_vision_fresh(void)
{
    return s_vision_time_ns != 0 && time_now_ns() - s_vision_time_ns < VISION_STALE_NS;
}

static int json_get_number(struct json_object *message, const char *key, double *out)
{
    struct json_object *obj = NULL;

    if (!json_object_object_get_ex(message, key, &obj) ||
        !(json_object_is_type(obj, json_type_double) ||
          json_object_is_type(obj, json_type_int))) {
        return 0;
    }
    *out = json_object_get_double(obj);
    return 1;
}

/* Apply a {"type":"settings", ...} message. Each field is handled on its own,
 * so a missing or invalid "mode" does not stop distance/height updating.
 * The page repeats its settings every 500 ms as a heartbeat, so only log changes. */
static void web_apply_settings(struct json_object *message, bool controller)
{
    struct json_object *mode_obj = NULL;
    double value;

    if (!controller) {
        /* A viewer that hasn't unlocked control can only ever stop the robot. */
        if (json_object_object_get_ex(message, "mode", &mode_obj) &&
            json_object_is_type(mode_obj, json_type_string) &&
            strcmp(json_object_get_string(mode_obj), "STOP") == 0 &&
            s_settings.mode != WEB_MODE_STOP) {
            s_settings.mode = WEB_MODE_STOP;
            printf("[web] Mode updated to STOP (from a browser that has not unlocked control)\n");
        }
        return;
    }

    if (json_object_object_get_ex(message, "mode", &mode_obj) &&
        json_object_is_type(mode_obj, json_type_string)) {
        const char *mode = json_object_get_string(mode_obj);
        web_mode_t old_mode = s_settings.mode;

        if (strcmp(mode, "FOLLOW") == 0) {
            s_settings.mode = WEB_MODE_FOLLOW;
        } else if (strcmp(mode, "MANUAL") == 0) {
            s_settings.mode = WEB_MODE_MANUAL;
        } else if (strcmp(mode, "STOP") == 0) {
            s_settings.mode = WEB_MODE_STOP;
        } else {
            fprintf(stderr, "[web] Unknown mode\n");
            s_settings.mode = WEB_MODE_STOP;
        }
        if (s_settings.mode != old_mode) {
            printf("[web] Mode updated to %s\n", web_mode_name(s_settings.mode));
        }
    }

    if (json_get_number(message, "set_distance_m", &value) &&
        value >= 0.5 && value <= 5.0 && (float)value != s_settings.set_distance_m) {
        s_settings.set_distance_m = (float)value;
        printf("[web] Follow distance: %.2f m\n", s_settings.set_distance_m);
    }

    if (json_get_number(message, "person_height_m", &value) &&
        value >= 0.5 && value <= 2.5 && (float)value != s_settings.person_height_m) {
        s_settings.person_height_m = (float)value;
        printf("[web] Person height: %.2f m\n", s_settings.person_height_m);
    }
}

int32_t web_handle_click(uint32_t frame, float x, float y)
{
    if (!web_vision_fresh()) {
        printf("[web] Click on frame %u dropped: Vision is not publishing boxes\n", (unsigned)frame);
        return PERSON_ID_NONE;
    }

    int32_t person = box_history_person_at(&s_history, frame, x, y);

    if (person == PERSON_ID_NONE) {
        printf("[web] Click at (%.2f, %.2f) on frame %u hit nobody; dropped\n",
               (double)x, (double)y, (unsigned)frame);
        return PERSON_ID_NONE; /* clicks on empty space are never published */
    }

    if (s_io.click_out != NULL) {
        web_to_vision_t click = { .frame = frame, .person_id = person };
        mailbox_publish(s_io.click_out, &click);
    }
    printf("[web] Click on frame %u selected person %d\n", (unsigned)frame, (int)person);
    return person;
}

/* {"type":"click","frame":N,"x":0..1,"y":0..1}; anything malformed is ignored. */
static void web_apply_click(struct json_object *message)
{
    struct json_object *frame_obj = NULL;
    double x, y;

    if (!json_object_object_get_ex(message, "frame", &frame_obj) ||
        !json_object_is_type(frame_obj, json_type_int) ||
        !json_get_number(message, "x", &x) || !json_get_number(message, "y", &y)) {
        fprintf(stderr, "[web] Malformed click ignored\n");
        return;
    }
    int64_t frame = json_object_get_int64(frame_obj);
    if (frame < 0 || frame > UINT32_MAX || x < 0.0 || x > 1.0 || y < 0.0 || y > 1.0) {
        fprintf(stderr, "[web] Click out of range ignored\n");
        return;
    }
    web_handle_click((uint32_t)frame, (float)x, (float)y);
}

/* {"type":"auth","token":"..."}. Sets conn->auth_reply (1 = unlocked, 2 = refused) for the reply. */
static void web_apply_auth(web_conn_t *conn, struct json_object *message)
{
    struct json_object *token_obj = NULL;
    uint64_t now = time_now_ns();

    conn->auth_reply = WEB_AUTH_REFUSED;
    if (conn->authed) {
        conn->auth_reply = WEB_AUTH_OK; /* already unlocked */
        return;
    }
    if (s_auth_locked_until_ns != 0 && now < s_auth_locked_until_ns) {
        fprintf(stderr, "[web] Unlock attempt refused: locked out after repeated wrong tokens\n");
        return;
    }

    bool ok = json_object_object_get_ex(message, "token", &token_obj) &&
              json_object_is_type(token_obj, json_type_string) &&
              web_token_matches(s_token, json_object_get_string(token_obj));
    if (ok) {
        conn->authed = true;
        conn->auth_reply = WEB_AUTH_OK;
        s_controller_count++;
        s_auth_failures_in_a_row = 0;
        printf("[web] A browser unlocked control (%d controlling)\n", s_controller_count);
        return;
    }

    /* never log the token that was tried */
    s_auth_failures_in_a_row++;
    conn->auth_failures++;
    fprintf(stderr, "[web] Wrong control token (%d on this connection, %d in a row)\n",
            conn->auth_failures, s_auth_failures_in_a_row);
    if (conn->auth_failures >= WEB_AUTH_MAX_FAILURES) {
        conn->close_me = true;
    }
    if (s_auth_failures_in_a_row >= WEB_AUTH_LOCKOUT_AFTER) {
        s_auth_locked_until_ns = now + WEB_AUTH_LOCKOUT_NS;
        s_auth_failures_in_a_row = 0;
        fprintf(stderr, "[web] Too many wrong tokens: unlocking disabled for %d s\n",
                (int)(WEB_AUTH_LOCKOUT_NS / 1000000000ull));
    }
}

void web_handle_message(web_conn_t *conn, const char *data, size_t len)
{
    /* Only a browser that has unlocked control counts as "the controlling browser is alive". */
    if (conn->authed) {
        s_settings.timestamp_ns = time_now_ns();
    }

    struct json_tokener *tokener = json_tokener_new();
    if (tokener == NULL) {
        return;
    }

    struct json_object *message = json_tokener_parse_ex(tokener, data, (int)len);

    if (json_tokener_get_error(tokener) == json_tokener_success &&
        message != NULL &&
        json_object_is_type(message, json_type_object)) {
        struct json_object *type_obj = NULL;

        if (json_object_object_get_ex(message, "type", &type_obj) &&
            json_object_is_type(type_obj, json_type_string)) {
            const char *type = json_object_get_string(type_obj);

            if (strcmp(type, "auth") == 0) {
                web_apply_auth(conn, message);
                if (conn->authed) {
                    s_settings.timestamp_ns = time_now_ns();
                }
            } else if (strcmp(type, "settings") == 0) {
                web_apply_settings(message, conn->authed);
                if (!conn->authed && !conn->warned_locked) {
                    conn->warned_locked = true; /* once per connection: the page repeats these */
                    printf("[web] A browser that has not unlocked control is only allowed to send STOP\n");
                }
            } else if (strcmp(type, "click") == 0) {
                if (conn->authed) {
                    web_apply_click(message);
                }
            }
        }
    } else {
        fprintf(stderr, "[web] Invalid JSON message\n");
    }

    if (message != NULL) {
        json_object_put(message);
    }
    json_tokener_free(tokener);
}

void web_client_opened(void)
{
    s_client_count++;
    vision_video_set_watched(true); /* encode Vision's frames only while someone watches */
    printf("[web] WebSocket client connected (%d open)\n", s_client_count);
}

void web_client_closed(web_conn_t *conn)
{
    if (s_client_count > 0) {
        s_client_count--;
    }
    if (s_client_count == 0) {
        vision_video_set_watched(false);
        s_video_len = 0; /* the picture queued now will be old when the next browser comes */
    }
    printf("[web] WebSocket client disconnected (%d open)\n", s_client_count);

    if (conn != NULL && conn->authed) {
        conn->authed = false;
        if (s_controller_count > 0) {
            s_controller_count--;
        }
        /* Only the last controlling browser leaving stops the robot. */
        if (s_controller_count == 0) {
            s_settings.mode = WEB_MODE_STOP;
            printf("[web] No controlling browser left; mode set to STOP\n");
        }
    }
}

void web_set_token_for_test(const char *token)
{
    snprintf(s_token, sizeof(s_token), "%s", token);
    s_auth_failures_in_a_row = 0;
    s_auth_locked_until_ns = 0;
}

bool web_auth_locked_out(void)
{
    return s_auth_locked_until_ns != 0 && time_now_ns() < s_auth_locked_until_ns;
}

void web_get_settings(web_to_behaviour_t *out)
{
    *out = s_settings;
}

/* Per-connection data: lets CLOSED only count connections that were established. */
typedef struct {
    int established;
    web_conn_t conn; /* control state of this browser */
    uint32_t sent_status; /* last sequence numbers sent to this browser */
    uint32_t sent_boxes;
    uint32_t sent_video;
    int last_was_video; /* boxes and video alternate, so neither starves the other */
} web_session_t;

static const char AUTH_OK_JSON[] = "{\"type\":\"auth\",\"ok\":true}";
static const char AUTH_REFUSED_JSON[] = "{\"type\":\"auth\",\"ok\":false}";

static int send_text(struct lws *wsi, text_msg_t *m)
{
    int n = lws_write(wsi, m->buf + LWS_PRE, m->len, LWS_WRITE_TEXT);
    return n < (int)m->len ? -1 : 0;
}

/* Send one thing this browser hasn't had yet (lws allows one write per writable event).
 * Status goes first; boxes and video take turns. */
static int web_send_pending(struct lws *wsi, web_session_t *session)
{
    /* the answer to an unlock attempt goes out before anything else */
    if (session->conn.auth_reply != WEB_AUTH_NONE) {
        text_msg_t reply = { 0 };
        const char *json = session->conn.auth_reply == WEB_AUTH_OK ? AUTH_OK_JSON : AUTH_REFUSED_JSON;
        reply.len = strlen(json);
        memcpy(reply.buf + LWS_PRE, json, reply.len);
        session->conn.auth_reply = WEB_AUTH_NONE;
        if (send_text(wsi, &reply) < 0 || session->conn.close_me) {
            return -1; /* too many wrong tokens on this connection: hang up after telling it */
        }
        lws_callback_on_writable(wsi);
        return 0;
    }

    bool want_status = s_status_msg.seq != session->sent_status;
    bool want_boxes = s_boxes_msg.seq != session->sent_boxes;
    bool want_video = s_video_seq != session->sent_video && s_video_buf != NULL && s_video_len > 0;

    if (want_status) {
        session->sent_status = s_status_msg.seq;
        if (send_text(wsi, &s_status_msg) < 0) {
            return -1;
        }
    } else if (want_video && (!want_boxes || !session->last_was_video)) {
        session->sent_video = s_video_seq;
        session->last_was_video = 1;
        int n = lws_write(wsi, s_video_buf + LWS_PRE, s_video_len, LWS_WRITE_BINARY);
        if (n < (int)s_video_len) {
            return -1;
        }
    } else if (want_boxes) {
        session->sent_boxes = s_boxes_msg.seq;
        session->last_was_video = 0;
        if (send_text(wsi, &s_boxes_msg) < 0) {
            return -1;
        }
    } else {
        return 0;
    }

    /* anything else waiting for this browser? */
    if (s_status_msg.seq != session->sent_status || s_boxes_msg.seq != session->sent_boxes ||
        (s_video_seq != session->sent_video && s_video_len > 0)) {
        lws_callback_on_writable(wsi);
    }
    return 0;
}

static int web_socket_callback(
    struct lws *wsi,
    enum lws_callback_reasons reason,
    void *user,
    void *in,
    size_t len)
{
    web_session_t *session = (web_session_t *)user;

    switch (reason) {
        case LWS_CALLBACK_FILTER_PROTOCOL_CONNECTION: {
            /* The WebSocket handshake. Called before any per-connection data exists. */
            char origin[256] = { 0 };
            char host[256] = { 0 };
            int origin_total = lws_hdr_total_length(wsi, WSI_TOKEN_ORIGIN);

            if (origin_total > 0) { /* browsers always send Origin; scripts and tools often don't */
                lws_hdr_copy(wsi, host, sizeof(host), WSI_TOKEN_HOST);
                if (lws_hdr_copy(wsi, origin, sizeof(origin), WSI_TOKEN_ORIGIN) <= 0 ||
                    !web_origin_allowed(origin, host)) {
                    fprintf(stderr, "[web] WebSocket from another origin refused\n");
                    return 1;
                }
            }
            break;
        }

        case LWS_CALLBACK_ESTABLISHED:
            if (s_client_count >= WEB_MAX_CLIENTS) {
                fprintf(stderr, "[web] Too many browsers connected (%d); refusing another\n",
                        s_client_count);
                return -1; /* session->established stays 0, so CLOSED won't count it */
            }
            session->established = 1;
            web_client_opened();
            lws_callback_on_writable(wsi); /* give the new browser the current status */
            break;

        case LWS_CALLBACK_SERVER_WRITEABLE:
            if (session != NULL && session->established && web_send_pending(wsi, session) < 0) {
                return -1; /* write failed, or too many wrong tokens: close this connection */
            }
            break;

        case LWS_CALLBACK_RECEIVE:
            if (session != NULL && session->established) {
                web_handle_message(&session->conn, (const char *)in, len);
                if (session->conn.auth_reply != WEB_AUTH_NONE) {
                    lws_callback_on_writable(wsi);
                }
            }
            break;

        case LWS_CALLBACK_RECEIVE_PONG:
            if (session != NULL && session->conn.authed) {
                s_settings.timestamp_ns = time_now_ns();
            }
            break;

        case LWS_CALLBACK_CLOSED:
            if (session != NULL && session->established) {
                session->established = 0;
                web_client_closed(&session->conn);
            }
            break;

        default:
            break;
    }

    return 0;
}


// WebSocket protocol registration
enum { PROTO_HTTP = 0, PROTO_ROBOT = 1 };

static const struct lws_protocols web_protocols[] = {
    [PROTO_HTTP] = {
        .name = "http",
        .callback = lws_callback_http_dummy,
        .per_session_data_size = 0,
        .rx_buffer_size = 0
    },
    [PROTO_ROBOT] = {
        .name = "robot-protocol",
        .callback = web_socket_callback,
        .per_session_data_size = sizeof(web_session_t),
        .rx_buffer_size = 4096
    },
    { 0 }
};


#define WEB_RATE_HZ 30 /* placeholder; matches the camera frame rate */

/*
 * lws_service() waits until a socket event or lws's next scheduled event, and some
 * libwebsockets versions ignore its timeout argument (0 can mean "up to 30 s"). A
 * stalled web loop stops publishing to Behaviour and cannot be shut down, so we
 * schedule a small repeating lws timer: the wait is then never longer than this.
 */
#define WEB_WAKE_US 5000

#define WEB_DEFAULT_DISTANCE_M 1.5f
#define WEB_DEFAULT_PERSON_HEIGHT_M 1.7f

/* Copy `json` into a message slot and mark it as new. */
static void set_text_msg(text_msg_t *m, const char *json, size_t len)
{
    memcpy(m->buf + LWS_PRE, json, len);
    m->len = len;
    m->seq++;
    s_news = true;
}

static void update_status_msg(void)
{
    bool vision_ok = web_vision_fresh();
    web_status_t st = {
        .mode = s_settings.mode,
        .set_distance_m = s_settings.set_distance_m,
        .person_height_m = s_settings.person_height_m,
        .target_id = vision_ok ? s_target_id : PERSON_ID_NONE, /* unknown while Vision is silent */
        .have_vision = vision_ok,
        .video_ok = web_video_live(),
        .clients = s_client_count,
    };
    char json[TEXT_MSG_MAX];
    size_t len = web_build_status_json(&st, json, sizeof(json));

    if (len > 0 && (len != s_status_msg.len ||
                    memcmp(json, s_status_msg.buf + LWS_PRE, len) != 0)) {
        set_text_msg(&s_status_msg, json, len);
    }
}

/* Take Vision's newest boxes: remember them for click matching and queue them for the browsers. */
void web_ingest_vision(const vision_to_web_t *v)
{
    box_history_push(&s_history, v);
    s_latest_vision_frame = v->frame;
    s_target_id = v->target_id;
    s_vision_time_ns = time_now_ns();

    char json[TEXT_MSG_MAX];
    size_t len = web_build_boxes_json(v, json, sizeof(json));
    if (len > 0) {
        set_text_msg(&s_boxes_msg, json, len);
    }
}

bool web_video_uses_vision(void)
{
    return s_video_from_vision;
}

bool web_video_live(void)
{
    return s_video_from_vision ? vision_video_is_live() : video_stream_is_live();
}

uint32_t web_video_header_frame(void)
{
    if (s_video_buf == NULL || s_video_len < VIDEO_HEADER_BYTES) {
        return 0;
    }
    const unsigned char *hdr = s_video_buf + LWS_PRE;
    return (uint32_t)hdr[0] << 24 | (uint32_t)hdr[1] << 16 | (uint32_t)hdr[2] << 8 | hdr[3];
}

/* Take the newest camera frame, if any, and put its Vision frame number in front of it: the real
 * one for Vision's frames, or the newest one we had when it arrived for the GStreamer stream
 * (which carries none, so that is only approximate). */
static void handle_video_frame(void)
{
    if (s_video_buf == NULL) {
        return;
    }
    unsigned char *jpeg = s_video_buf + LWS_PRE + VIDEO_HEADER_BYTES;
    uint32_t frame = s_latest_vision_frame;
    size_t n = s_video_from_vision
                   ? vision_video_get_latest(jpeg, VIDEO_MAX_JPEG, &s_video_src_seq, &frame)
                   : video_stream_get_latest(jpeg, VIDEO_MAX_JPEG, &s_video_src_seq);
    if (n == 0) {
        return;
    }
    unsigned char *hdr = s_video_buf + LWS_PRE;
    hdr[0] = (unsigned char)(frame >> 24);
    hdr[1] = (unsigned char)(frame >> 16);
    hdr[2] = (unsigned char)(frame >> 8);
    hdr[3] = (unsigned char)frame;
    s_video_len = VIDEO_HEADER_BYTES + n;
    s_video_seq++;
    s_news = true;
}

static lws_sorted_usec_list_t s_wake_sul;

static void wake_cb(lws_sorted_usec_list_t *sul)
{
    if (web_context != NULL) {
        lws_sul_schedule(web_context, 0, sul, wake_cb, WEB_WAKE_US);
    }
}

static void *web_loop(void *arg)
{
    (void)arg;

    const uint64_t tick_ns = 1000000000ull / WEB_RATE_HZ;
    uint64_t next_tick_ns = time_now_ns();
    uint32_t vision_seq = 0;

    while (module_thread_should_run(&s_thread)) {
        /* Returns on a socket event or within WEB_WAKE_US. Each pass sends at most one
         * message per browser, so boxes, video and status get out over a few passes. */
        if (web_context != NULL) {
            lws_service(web_context, 0);
        } else {
            time_sleep_ms(WEB_WAKE_US / 1000); /* headless (tests): nothing to wait on, so don't spin */
        }

        uint64_t now_ns = time_now_ns();
        if (now_ns < next_tick_ns) {
            continue;
        }
        next_tick_ns += tick_ns;
        if (now_ns > next_tick_ns) {
            next_tick_ns = now_ns + tick_ns; /* fell behind: don't try to catch up */
        }

        /* ---- once per tick (WEB_RATE_HZ) ---- */
        vision_to_web_t boxes;
        if (mailbox_read_latest(s_io.vision_in, &boxes, &vision_seq, NULL)) {
            web_ingest_vision(&boxes);
        }
        handle_video_frame();
        update_status_msg();

        /* Wake the browsers once per tick if there is news; a browser that still has more
         * to receive asks for its next turn itself (see web_send_pending). */
        if (s_news && web_context != NULL && s_client_count > 0) {
            lws_callback_on_writable_all_protocol(web_context, &web_protocols[PROTO_ROBOT]);
        }
        s_news = false;

        if (s_settings.mode != WEB_MODE_STOP &&
            now_ns - s_settings.timestamp_ns > WEB_HEARTBEAT_TIMEOUT_NS) {
            s_settings.mode = WEB_MODE_STOP;
            printf("[web] No heartbeat from the controlling browser for 2 s; mode set to STOP\n");
            s_news = true; /* tell the browsers on the next tick */
        }

        mailbox_publish(s_io.behaviour_out, &s_settings);
    }
    return NULL;
}

int web_init_headless(const web_io_t *io)
{
    if (io == NULL || io->vision_in == NULL || io->click_out == NULL || io->behaviour_out == NULL) {
        fprintf(stderr, "[web] init: missing mailbox\n");
        return -1;
    }
    s_io = *io;

    s_settings = (web_to_behaviour_t){0};
    s_settings.mode = WEB_MODE_STOP;
    s_settings.set_distance_m = WEB_DEFAULT_DISTANCE_M;
    s_settings.person_height_m = WEB_DEFAULT_PERSON_HEIGHT_M;
    s_client_count = 0;
    vision_video_set_watched(false);
    s_controller_count = 0;
    s_auth_failures_in_a_row = 0;
    s_auth_locked_until_ns = 0;

    box_history_init(&s_history);
    s_latest_vision_frame = 0;
    s_target_id = PERSON_ID_NONE;
    s_vision_time_ns = 0;
    s_boxes_msg = (text_msg_t){ 0 };
    s_status_msg = (text_msg_t){ 0 };
    s_video_len = 0;
    s_video_seq = 0;
    s_video_src_seq = 0;

    /* The picture comes from Vision when main.c gives us get_frame, unless WEB_VIDEO_SOURCE=tcp
     * asks for the GStreamer stream instead (see web.h). */
    const char *source = getenv("WEB_VIDEO_SOURCE");
    bool want_tcp = source != NULL && strcmp(source, "tcp") == 0;
    if (source != NULL && source[0] != '\0' && !want_tcp && strcmp(source, "vision") != 0) {
        fprintf(stderr, "[web] WEB_VIDEO_SOURCE=%s is not \"vision\" or \"tcp\"; ignored\n", source);
    }
    s_video_from_vision = io->get_frame != NULL && !want_tcp;

    if (s_video_buf == NULL) {
        s_video_buf = malloc(LWS_PRE + VIDEO_HEADER_BYTES + VIDEO_MAX_JPEG);
        if (s_video_buf == NULL) {
            fprintf(stderr, "[web] init: out of memory\n");
            return -1;
        }
    }
    return 0;
}

int web_init(const web_io_t *io)
{
    if (web_init_headless(io) != 0) {
        return -1;
    }

    /* The control token (see web_auth.h). It is not in the repository, and its value is only
     * ever printed when we made it up ourselves, because then this console is the only place
     * the user can learn it. */
    switch (web_token_load(s_token, sizeof(s_token))) {
    case WEB_TOKEN_FROM_ENV:
        printf("[web] Control token loaded from ROBOT_WEB_TOKEN\n");
        break;
    case WEB_TOKEN_FROM_FILE:
        printf("[web] Control token loaded from the token file\n");
        break;
    case WEB_TOKEN_GENERATED:
        printf("[web] Control token for this run: %s   (set ROBOT_WEB_TOKEN to choose your own)\n",
               s_token);
        break;
    default:
        fprintf(stderr, "[web] Could not make a control token: control from the webpage is disabled "
                "(STOP still works)\n");
        break;
    }

    /* Relative to where the robot is started: `cmake --install` puts the page
     * in <prefix>/static next to `robot`, and the board runs from <prefix>. */
    static const struct lws_http_mount mount = {
        .mountpoint = "/",
        .origin = "static",
        .def = "index.html",
        .origin_protocol = LWSMPRO_FILE,
        .mountpoint_len = 1
    };

    struct lws_context_creation_info info = {0};

    info.port = WEB_PORT;
    info.protocols = web_protocols;
    info.mounts = &mount;
    info.options = LWS_SERVER_OPTION_HTTP_HEADERS_SECURITY_BEST_PRACTICES_ENFORCE;

    /* WEB_BIND=<interface name or IP> listens on that interface only (e.g. the USB link to the
     * host, 192.168.7.2) instead of every network the board is on. */
    const char *bind_to = getenv("WEB_BIND");
    char bind_iface[64];
    if (bind_to != NULL && bind_to[0] != '\0') {
        if (!web_resolve_bind(bind_to, bind_iface, sizeof(bind_iface))) {
            /* Don't quietly fall back to listening everywhere: that is what the user was avoiding. */
            fprintf(stderr, "[web] WEB_BIND=%s matches no network interface or address; not starting\n",
                    bind_to);
            return -1;
        }
        info.iface = bind_iface;
    }

    web_context = lws_create_context(&info);
    if (web_context == NULL) {
        fprintf(stderr, "[web] Failed to create WebSocket server\n");
        return -1;
    }

    memset(&s_wake_sul, 0, sizeof(s_wake_sul)); /* a previous context may have left it linked */
    lws_sul_schedule(web_context, 0, &s_wake_sul, wake_cb, WEB_WAKE_US);

    printf("[web] Server initialized on port %d (%s)\n", WEB_PORT,
           info.iface != NULL ? info.iface : "all interfaces");
    return 0;
}

static void stop_video_source(void)
{
    vision_video_stop(); /* both are safe to stop when they never started */
    video_stream_stop();
}

int web_start(void)
{
    /* Video is optional: without it the page still shows boxes and status. Vision may not have a
     * frame yet (the source waits for one); if GStreamer isn't up yet the reader keeps retrying. */
    if (s_video_from_vision) {
        if (vision_video_start(s_io.get_frame) == 0) {
            printf("[web] video: JPEG-encoding Vision's frames (%dx%d, quality %d, up to %d a second)\n",
                   WEB_VIDEO_W, WEB_VIDEO_H, JPEG_ENCODE_QUALITY, VISION_VIDEO_RATE_HZ);
        } else {
            fprintf(stderr, "[web] video encoder failed to start; continuing without video\n");
        }
    } else {
        printf("[web] video: reading the GStreamer MJPEG stream%s\n",
               s_io.get_frame != NULL ? " (WEB_VIDEO_SOURCE=tcp)" : "");
        if (video_stream_start(VIDEO_STREAM_DEFAULT_HOST, VIDEO_STREAM_DEFAULT_PORT) != 0) {
            fprintf(stderr, "[web] video stream reader failed to start; continuing without video\n");
        }
    }
    if (module_thread_start(&s_thread, "web", web_loop, NULL, 0) != 0) {
        stop_video_source();
        return -1;
    }
    return 0;
}

void web_stop(void)
{
    module_thread_stop(&s_thread);
    stop_video_source();
}

void web_cleanup(void)
{
    if (web_context != NULL) {
        lws_context_destroy(web_context);
        web_context = NULL;
    }
    free(s_video_buf);
    s_video_buf = NULL;
    s_io = (web_io_t){ 0 };
}
