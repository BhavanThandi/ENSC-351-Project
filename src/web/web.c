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

#define WEB_PORT 8080

static struct lws_context *web_context = NULL;
static web_to_behaviour_t s_settings;

static int web_socket_callback(
    struct lws *wsi,
    enum lws_callback_reasons reason,
    void *user,
    void *in,
    size_t len)
{
    (void)wsi;
    (void)user;
    (void)in;
    (void)len;

    switch (reason) {
        case LWS_CALLBACK_ESTABLISHED:
            printf("[web] WebSocket client connected\n");
            break;

case LWS_CALLBACK_RECEIVE: {
    printf("[web] Received %zu bytes: %.*s\n",
           len, (int)len, (const char *)in);

    struct json_tokener *tokener = json_tokener_new();
    if (tokener == NULL) {
        break;
    }

    struct json_object *message =
        json_tokener_parse_ex(tokener, (const char *)in, (int)len);

    if (json_tokener_get_error(tokener) == json_tokener_success &&
        message != NULL &&
        json_object_is_type(message, json_type_object)) {

        struct json_object *type_obj = NULL;

        if (json_object_object_get_ex(message, "type", &type_obj) &&
            json_object_is_type(type_obj, json_type_string)) {

            const char *type = json_object_get_string(type_obj);

if (strcmp(type, "settings") == 0) {
    struct json_object *mode_obj = NULL;

    if (json_object_object_get_ex(message, "mode", &mode_obj) &&
        json_object_is_type(mode_obj, json_type_string)) {

        const char *mode = json_object_get_string(mode_obj);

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
        printf("[web] Mode updated to %s\n",
               web_mode_name(s_settings.mode));
struct json_object *distance_obj = NULL;
struct json_object *height_obj = NULL;

if (json_object_object_get_ex(message, "set_distance_m", &distance_obj) &&
    (json_object_is_type(distance_obj, json_type_double) ||
     json_object_is_type(distance_obj, json_type_int))) {

    double distance = json_object_get_double(distance_obj);

    if (distance >= 0.5 && distance <= 5.0) {
        s_settings.set_distance_m = (float)distance;
    }
}

    if (json_object_object_get_ex(message, "person_height_m", &height_obj) &&
    (json_object_is_type(height_obj, json_type_double) ||
     json_object_is_type(height_obj, json_type_int))) {

    double height = json_object_get_double(height_obj);

    if (height >= 0.5 && height <= 2.5) {
        s_settings.person_height_m = (float)height;
    }
}

      printf("[web] Distance: %.2f m, Height: %.2f m\n",
       s_settings.set_distance_m,
       s_settings.person_height_m);
    }
}        }
    } else {
        fprintf(stderr, "[web] Invalid JSON message\n");
    }

    if (message != NULL) {
        json_object_put(message);
    }
    json_tokener_free(tokener);
    break;
}
        case LWS_CALLBACK_CLOSED:
        s_settings.mode = WEB_MODE_STOP;
        printf("[web] WebSocket client disconnected; mode set to STOP\n");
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
        .per_session_data_size = 0,
        .rx_buffer_size = 4096
    },
{ 0 }

};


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
        // TODO(Joban): on a mode/settings message, update settings.

        s_settings.timestamp_ns = time_now_ns();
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

static const struct lws_http_mount mount = {
    .mountpoint = "/",
    .origin = "src/web/static",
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
