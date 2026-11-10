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
#include <string.h>
#include <libwebsockets.h>
#include <json-c/json.h>

#include "common/module_thread.h"
#include "common/time_util.h"
#include "interfaces/vision_to_web.h"
#include "interfaces/web_to_behaviour.h"
#include "interfaces/web_to_vision.h"
#include "web/web_internal.h"

#define WEB_PORT 8080

static struct lws_context *web_context = NULL;
static web_to_behaviour_t s_settings;
static int s_client_count = 0; /* open WebSocket connections; only touched from the web thread */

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
static void web_apply_settings(struct json_object *message)
{
    struct json_object *mode_obj = NULL;
    double value;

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

void web_handle_message(const char *data, size_t len)
{
    /* Any message from a connected client proves the browser is alive. */
    s_settings.timestamp_ns = time_now_ns();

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
            json_object_is_type(type_obj, json_type_string) &&
            strcmp(json_object_get_string(type_obj), "settings") == 0) {
            web_apply_settings(message);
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
    printf("[web] WebSocket client connected (%d open)\n", s_client_count);
}

void web_client_closed(void)
{
    if (s_client_count > 0) {
        s_client_count--;
    }
    printf("[web] WebSocket client disconnected (%d open)\n", s_client_count);

    /* Only the last controlling browser leaving stops the robot. */
    if (s_client_count == 0) {
        s_settings.mode = WEB_MODE_STOP;
        printf("[web] No clients left; mode set to STOP\n");
    }
}

void web_get_settings(web_to_behaviour_t *out)
{
    *out = s_settings;
}

/* Per-connection data: lets CLOSED only count connections that were established. */
typedef struct {
    int established;
} web_session_t;

static int web_socket_callback(
    struct lws *wsi,
    enum lws_callback_reasons reason,
    void *user,
    void *in,
    size_t len)
{
    (void)wsi;
    web_session_t *session = (web_session_t *)user;

    switch (reason) {
        case LWS_CALLBACK_ESTABLISHED:
            session->established = 1;
            web_client_opened();
            break;

        case LWS_CALLBACK_RECEIVE:
            web_handle_message((const char *)in, len);
            break;

        case LWS_CALLBACK_RECEIVE_PONG:
            s_settings.timestamp_ns = time_now_ns();
            break;

        case LWS_CALLBACK_CLOSED:
            if (session != NULL && session->established) {
                session->established = 0;
                web_client_closed();
            }
            break;

        default:
            break;
    }

    return 0;
}


// WebSocket protocol registration
static const struct lws_protocols web_protocols[] = {
    {
        .name = "http",
        .callback = lws_callback_http_dummy,
        .per_session_data_size = 0,
        .rx_buffer_size = 0
    },
    {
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

static web_io_t s_io;
static module_thread_t s_thread;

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

    periodic_timer_t timer;
    periodic_timer_init(&timer, WEB_RATE_HZ);

    uint32_t vision_seq = 0;

    while (module_thread_should_run(&s_thread)) {
        if (web_context != NULL) {
            lws_service(web_context, 0);
        }
        vision_to_web_t boxes;
        if (mailbox_read_latest(s_io.vision_in, &boxes, &vision_seq, NULL)) {
            // TODO(Joban): send boxes to connected browsers over the WebSocket (JSON format in docs/interfaces.md).
            // TODO(Joban): keep the last ~1-2 s of frames' boxes for click matching.
        }

        // TODO(Joban): serve src/web/static over HTTP; accept WebSocket connections.
        // TODO(Joban): hardware H.264 encode of the camera stream (separate thread).
        // TODO(Joban): on a click message, look up that frame's boxes; if the click is inside one,
        //              publish a web_to_vision_t with its ID to s_io.click_out.

        mailbox_publish(s_io.behaviour_out, &s_settings);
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

    s_settings = (web_to_behaviour_t){0};
    s_settings.mode = WEB_MODE_STOP;
    s_settings.set_distance_m = WEB_DEFAULT_DISTANCE_M;
    s_settings.person_height_m = WEB_DEFAULT_PERSON_HEIGHT_M;
    s_client_count = 0;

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

    web_context = lws_create_context(&info);
    if (web_context == NULL) {
        fprintf(stderr, "[web] Failed to create WebSocket server\n");
        return -1;
    }

    lws_sul_schedule(web_context, 0, &s_wake_sul, wake_cb, WEB_WAKE_US);

    printf("[web] Server initialized on port %d\n", WEB_PORT);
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
    if (web_context != NULL) {
        lws_context_destroy(web_context);
        web_context = NULL;
    }
    s_io = (web_io_t){ 0 };
}
