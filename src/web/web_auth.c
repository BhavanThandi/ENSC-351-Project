/*
 * web_auth.c - see web_auth.h.
 */
#include "web/web_auth.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define TOKEN_FILE_DEFAULT "web_token"
/* Exactly 32 symbols (the code below masks with 31). No 0/O/1/I: easy to read and type. */
static const char ALPHABET[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
_Static_assert(sizeof(ALPHABET) == 32 + 1, "the token alphabet must have exactly 32 symbols");

/* Strip trailing whitespace and check the length; true if usable. */
static bool clean_and_check(char *token, const char *source)
{
    size_t n = strlen(token);
    while (n > 0 && isspace((unsigned char)token[n - 1])) {
        token[--n] = '\0';
    }
    if (n < WEB_TOKEN_MIN_LEN || n > WEB_TOKEN_MAX_LEN) {
        fprintf(stderr, "[web] token from %s ignored: it must be %d-%d characters\n", source,
                WEB_TOKEN_MIN_LEN, WEB_TOKEN_MAX_LEN);
        return false;
    }
    return true;
}

static bool generate(char *out)
{
    unsigned char raw[WEB_GENERATED_TOKEN_LEN];
    FILE *f = fopen("/dev/urandom", "rb");
    if (f == NULL) {
        return false;
    }
    size_t got = fread(raw, 1, sizeof(raw), f);
    fclose(f);
    if (got != sizeof(raw)) {
        return false;
    }
    for (size_t i = 0; i < sizeof(raw); i++) {
        out[i] = ALPHABET[raw[i] & 31]; /* 32 symbols: no modulo bias */
    }
    out[sizeof(raw)] = '\0';
    return true;
}

web_token_source_t web_token_load(char *out, size_t cap)
{
    if (out == NULL || cap < WEB_TOKEN_MAX_LEN + 1) {
        return WEB_TOKEN_NONE;
    }
    out[0] = '\0';

    const char *env = getenv("ROBOT_WEB_TOKEN");
    if (env != NULL && env[0] != '\0') {
        snprintf(out, cap, "%s", env);
        if (strlen(env) <= WEB_TOKEN_MAX_LEN && clean_and_check(out, "ROBOT_WEB_TOKEN")) {
            return WEB_TOKEN_FROM_ENV;
        }
        out[0] = '\0';
    }

    const char *path = getenv("ROBOT_WEB_TOKEN_FILE");
    if (path == NULL || path[0] == '\0') {
        path = TOKEN_FILE_DEFAULT;
    }
    FILE *f = fopen(path, "r");
    if (f != NULL) {
        char line[WEB_TOKEN_MAX_LEN + 8] = { 0 };
        bool read_ok = fgets(line, sizeof(line), f) != NULL;
        fclose(f);
        if (read_ok && clean_and_check(line, path)) {
            snprintf(out, cap, "%s", line);
            return WEB_TOKEN_FROM_FILE;
        }
    }

    if (generate(out)) {
        return WEB_TOKEN_GENERATED;
    }
    out[0] = '\0';
    return WEB_TOKEN_NONE;
}

bool web_token_matches(const char *expected, const char *given)
{
    if (expected == NULL || given == NULL) {
        return false;
    }
    size_t el = strnlen(expected, WEB_TOKEN_MAX_LEN + 1);
    size_t gl = strnlen(given, WEB_TOKEN_MAX_LEN + 1);
    if (el == 0 || el > WEB_TOKEN_MAX_LEN) {
        return false;
    }

    /* Always walk the full maximum length so the time doesn't reveal how much matched. */
    unsigned diff = (unsigned)(el != gl);
    for (size_t i = 0; i < WEB_TOKEN_MAX_LEN; i++) {
        unsigned char a = i < el ? (unsigned char)expected[i] : 0;
        unsigned char b = i < gl ? (unsigned char)given[i] : 0;
        diff |= (unsigned)(a ^ b);
    }
    return diff == 0;
}

bool web_origin_allowed(const char *origin, const char *host)
{
    if (origin == NULL || host == NULL || host[0] == '\0') {
        return false;
    }
    const char *rest = NULL;
    if (strncasecmp(origin, "http://", 7) == 0) {
        rest = origin + 7;
    } else if (strncasecmp(origin, "https://", 8) == 0) {
        rest = origin + 8;
    } else {
        return false; /* "null" (file://, sandboxed pages) and anything else */
    }
    return strcasecmp(rest, host) == 0; /* host[:port], nothing more */
}

bool web_resolve_bind(const char *want, char *iface, size_t cap)
{
    if (want == NULL || want[0] == '\0' || iface == NULL || cap == 0) {
        return false;
    }
    struct ifaddrs *list = NULL;
    if (getifaddrs(&list) != 0) {
        return false;
    }

    bool found = false;
    for (const struct ifaddrs *a = list; a != NULL && !found; a = a->ifa_next) {
        if (a->ifa_name == NULL) {
            continue;
        }
        bool match = strcmp(a->ifa_name, want) == 0;
        if (!match && a->ifa_addr != NULL && a->ifa_addr->sa_family == AF_INET) {
            char text[INET_ADDRSTRLEN];
            const struct sockaddr_in *in = (const struct sockaddr_in *)a->ifa_addr;
            match = inet_ntop(AF_INET, &in->sin_addr, text, sizeof(text)) != NULL &&
                    strcmp(text, want) == 0;
        }
        if (match && strlen(a->ifa_name) < cap) {
            snprintf(iface, cap, "%s", a->ifa_name);
            found = true;
        }
    }
    freeifaddrs(list);
    return found;
}
