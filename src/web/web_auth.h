/*
 * web_auth.h - what keeps strangers from driving the robot over the WebSocket.
 *
 *  - The control token: a shared secret the browser must present before its mode /
 *    settings / click messages are obeyed. It is never stored in the repository:
 *    it comes from the ROBOT_WEB_TOKEN environment variable, or from a one-line file
 *    (./web_token, or the path in ROBOT_WEB_TOKEN_FILE), or, if neither is set, a
 *    random token is generated for this run and printed on the robot's console.
 *  - The Origin check: browsers always say which web page opened a WebSocket. Only
 *    pages served by the robot itself (Origin host == Host header) are accepted, so
 *    some other web page can't make a visitor's browser drive the robot.
 */
#ifndef WEB_WEB_AUTH_H
#define WEB_WEB_AUTH_H

#include <stdbool.h>
#include <stddef.h>

#define WEB_TOKEN_MIN_LEN 8
#define WEB_TOKEN_MAX_LEN 64
#define WEB_GENERATED_TOKEN_LEN 10 /* 10 characters from a 32-letter alphabet = 50 bits */

typedef enum {
    WEB_TOKEN_NONE = -1,   /* no token could be made: control stays locked */
    WEB_TOKEN_FROM_ENV = 0,
    WEB_TOKEN_FROM_FILE,
    WEB_TOKEN_GENERATED,
} web_token_source_t;

/* Fill `out` (capacity `cap`, at least WEB_TOKEN_MAX_LEN + 1) with the token to use.
 * A configured token shorter than WEB_TOKEN_MIN_LEN or longer than WEB_TOKEN_MAX_LEN
 * is refused (with a message on stderr) and the next source is tried. */
web_token_source_t web_token_load(char *out, size_t cap);

/* True if `given` equals `expected`. Takes the same time wherever they differ, and is
 * always false for an empty `expected` (no token = nobody can unlock). */
bool web_token_matches(const char *expected, const char *given);

/* Is a WebSocket opened by a page with this Origin header allowed, given the Host
 * header of the request? Accepts only "http(s)://<exactly the Host header>". */
bool web_origin_allowed(const char *origin, const char *host);

/* WEB_BIND support. `want` is a network interface name ("usb0", "lo") or an IPv4 address
 * that belongs to one ("192.168.7.2"). On success the interface's name is copied to `iface`
 * (libwebsockets only binds by name and silently ignores an address). Returns false if
 * nothing matches: the caller must then refuse to start rather than listen everywhere. */
bool web_resolve_bind(const char *want, char *iface, size_t cap);

#endif /* WEB_WEB_AUTH_H */
