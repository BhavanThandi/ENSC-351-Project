/*
 * web_internal.h - Web module internals, exposed so tests/test_web.c can
 * exercise message handling without a network. Not for other modules.
 */
#ifndef WEB_WEB_INTERNAL_H
#define WEB_WEB_INTERNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "interfaces/vision_to_web.h"
#include "interfaces/web_to_behaviour.h"
#include "web/web.h"

/* Control state of one browser connection. */
enum { WEB_AUTH_NONE = 0, WEB_AUTH_OK = 1, WEB_AUTH_REFUSED = 2 };
typedef struct {
    bool authed;        /* has presented the control token */
    int auth_reply;     /* WEB_AUTH_*: answer waiting to be sent to this browser */
    int auth_failures;  /* wrong tokens on this connection */
    bool close_me;      /* too many wrong tokens: hang up after the reply */
    bool warned_locked; /* already logged that this browser is view-only */
} web_conn_t;

/* Handle one text message from a browser. Messages from a connection that has not unlocked
 * control (see web_auth.h) are ignored, except {"type":"settings","mode":"STOP"}; only a
 * connection that has unlocked control refreshes the heartbeat timestamp. */
void web_handle_message(web_conn_t *conn, const char *data, size_t len);
/* A WebSocket connection was established / closed. STOP once the last controlling one closes. */
void web_client_opened(void);
void web_client_closed(web_conn_t *conn);
/* Use this control token instead of the configured one, and clear any lockout. */
void web_set_token_for_test(const char *token);
/* True while unlocking is disabled after repeated wrong tokens. */
bool web_auth_locked_out(void);
/* Like web_init() but without opening the network server, for tests. */
int web_init_headless(const web_io_t *io);
/* Take Vision's newest boxes (what web_loop does for each vision_to_web_t it reads). */
void web_ingest_vision(const vision_to_web_t *v);
/* True if Vision's boxes arrived within the last second (see VISION_STALE_NS in web.c). */
bool web_vision_fresh(void);
/* A click on the video: returns the person it hit (and publishes web_to_vision_t),
 * or PERSON_ID_NONE if it hit nobody or Vision is silent (nothing is published). */
int32_t web_handle_click(uint32_t frame, float x, float y);
/* Copy of the settings that web_loop publishes to Behaviour. */
void web_get_settings(web_to_behaviour_t *out);
/* True if the video comes from web_io_t.get_frame (chosen by web_init / web_init_headless). */
bool web_video_uses_vision(void);
/* The status's "video" flag: the active video source has had a frame in the last 1.5 s. */
bool web_video_live(void);
/* The Vision frame number in the header of the newest picture queued for the browsers, 0 if
 * none. Only call it while the web thread is stopped (it reads the web thread's buffer). */
uint32_t web_video_header_frame(void);

#endif /* WEB_WEB_INTERNAL_H */
