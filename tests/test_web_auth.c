/*
 * test_web_auth.c - the pieces that keep strangers from driving the robot:
 * the WebSocket Origin check, the constant-time token comparison, and where
 * the control token comes from.
 */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "web/web_auth.h"
#include "test_util.h"

static void test_origin(void)
{
    /* the robot's own page: Origin is exactly http(s)://<the Host header> */
    CHECK(web_origin_allowed("http://192.168.7.2:8080", "192.168.7.2:8080"));
    CHECK(web_origin_allowed("http://localhost:8080", "localhost:8080"));
    CHECK(web_origin_allowed("HTTP://Robot.Local:8080", "robot.local:8080")); /* case-insensitive */
    CHECK(web_origin_allowed("https://192.168.7.2:8080", "192.168.7.2:8080"));
    CHECK(web_origin_allowed("http://robot.local", "robot.local")); /* default port, in both */

    /* some other web page */
    CHECK(!web_origin_allowed("http://evil.example", "192.168.7.2:8080"));
    CHECK(!web_origin_allowed("http://evil.example:8080", "192.168.7.2:8080"));
    CHECK(!web_origin_allowed("http://192.168.7.2:8081", "192.168.7.2:8080"));   /* other port */
    CHECK(!web_origin_allowed("http://192.168.7.2", "192.168.7.2:8080"));        /* port missing */
    CHECK(!web_origin_allowed("http://192.168.7.2:8080.evil.example", "192.168.7.2:8080"));
    CHECK(!web_origin_allowed("http://192.168.7.2:8080@evil.example", "192.168.7.2:8080"));
    CHECK(!web_origin_allowed("http://evil.example/192.168.7.2:8080", "192.168.7.2:8080"));
    CHECK(!web_origin_allowed("http://192.168.7.2:8080/", "192.168.7.2:8080")); /* Origin has no path */

    /* pages with no real origin, other schemes, junk */
    CHECK(!web_origin_allowed("null", "192.168.7.2:8080"));
    CHECK(!web_origin_allowed("file://", "192.168.7.2:8080"));
    CHECK(!web_origin_allowed("ftp://192.168.7.2:8080", "192.168.7.2:8080"));
    CHECK(!web_origin_allowed("192.168.7.2:8080", "192.168.7.2:8080"));
    CHECK(!web_origin_allowed("", "192.168.7.2:8080"));
    CHECK(!web_origin_allowed("http://", ""));
    CHECK(!web_origin_allowed(NULL, "192.168.7.2:8080"));
    CHECK(!web_origin_allowed("http://192.168.7.2:8080", NULL));
    CHECK(!web_origin_allowed("http://192.168.7.2:8080", "")); /* no Host header: refuse */
}

static void test_matches(void)
{
    CHECK(web_token_matches("correct-horse", "correct-horse"));
    CHECK(!web_token_matches("correct-horse", "correct-horsE"));
    CHECK(!web_token_matches("correct-horse", "correct-hors"));   /* prefix */
    CHECK(!web_token_matches("correct-horse", "correct-horses")); /* longer */
    CHECK(!web_token_matches("correct-horse", ""));
    CHECK(!web_token_matches("correct-horse", NULL));
    CHECK(!web_token_matches(NULL, "correct-horse"));

    /* no token configured: nobody can unlock, not even with an empty guess */
    CHECK(!web_token_matches("", ""));
    CHECK(!web_token_matches("", "anything"));

    /* absurd lengths are just "no", and don't read past anything */
    char big[300];
    memset(big, 'a', sizeof(big) - 1);
    big[sizeof(big) - 1] = '\0';
    CHECK(!web_token_matches("correct-horse", big));
    CHECK(!web_token_matches(big, big)); /* an over-long *configured* token is unusable too */

    char longest[WEB_TOKEN_MAX_LEN + 1];
    memset(longest, 'z', WEB_TOKEN_MAX_LEN);
    longest[WEB_TOKEN_MAX_LEN] = '\0';
    CHECK(web_token_matches(longest, longest));
}

static void set_env(const char *name, const char *value)
{
    if (value != NULL) {
        CHECK(setenv(name, value, 1) == 0);
    } else {
        unsetenv(name);
    }
}

static void test_load(void)
{
    char token[WEB_TOKEN_MAX_LEN + 1];

    /* nothing configured, and a token file that doesn't exist: one is made up */
    set_env("ROBOT_WEB_TOKEN", NULL);
    set_env("ROBOT_WEB_TOKEN_FILE", "/nonexistent/web_token");
    CHECK(web_token_load(token, sizeof(token)) == WEB_TOKEN_GENERATED);
    CHECK(strlen(token) == WEB_GENERATED_TOKEN_LEN);
    for (size_t i = 0; i < strlen(token); i++) {
        CHECK(strchr("ABCDEFGHJKLMNPQRSTUVWXYZ23456789", token[i]) != NULL);
    }
    /* every one of the 32 symbols can come out (none is cut short, none is missing) */
    int seen[256] = { 0 };
    for (int i = 0; i < 400; i++) {
        char t[WEB_TOKEN_MAX_LEN + 1];
        CHECK(web_token_load(t, sizeof(t)) == WEB_TOKEN_GENERATED);
        CHECK(strlen(t) == WEB_GENERATED_TOKEN_LEN);
        for (size_t k = 0; k < strlen(t); k++) {
            seen[(unsigned char)t[k]] = 1;
        }
    }
    int distinct = 0;
    for (int c = 0; c < 256; c++) {
        distinct += seen[c];
    }
    CHECK(distinct == 32);
    char second[WEB_TOKEN_MAX_LEN + 1];
    CHECK(web_token_load(second, sizeof(second)) == WEB_TOKEN_GENERATED);
    CHECK(strcmp(token, second) != 0); /* different every run */

    /* the environment variable wins */
    set_env("ROBOT_WEB_TOKEN", "from-the-env-123");
    CHECK(web_token_load(token, sizeof(token)) == WEB_TOKEN_FROM_ENV);
    CHECK(strcmp(token, "from-the-env-123") == 0);

    /* too short or too long is refused, not used */
    set_env("ROBOT_WEB_TOKEN", "short");
    CHECK(web_token_load(token, sizeof(token)) == WEB_TOKEN_GENERATED);
    char huge[200];
    memset(huge, 'q', sizeof(huge) - 1);
    huge[sizeof(huge) - 1] = '\0';
    set_env("ROBOT_WEB_TOKEN", huge);
    CHECK(web_token_load(token, sizeof(token)) == WEB_TOKEN_GENERATED);

    /* a token file, with the trailing newline an editor leaves */
    set_env("ROBOT_WEB_TOKEN", NULL);
    char path[] = "./web_token_test_XXXXXX";
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    const char contents[] = "from-the-file-9\n";
    CHECK(write(fd, contents, sizeof(contents) - 1) == (ssize_t)(sizeof(contents) - 1));
    close(fd);
    set_env("ROBOT_WEB_TOKEN_FILE", path);
    CHECK(web_token_load(token, sizeof(token)) == WEB_TOKEN_FROM_FILE);
    CHECK(strcmp(token, "from-the-file-9") == 0);

    /* ...and the environment still beats the file */
    set_env("ROBOT_WEB_TOKEN", "env-over-file-1");
    CHECK(web_token_load(token, sizeof(token)) == WEB_TOKEN_FROM_ENV);
    CHECK(strcmp(token, "env-over-file-1") == 0);
    set_env("ROBOT_WEB_TOKEN", NULL);

    /* a file with a too-short token is ignored */
    fd = open(path, O_WRONLY | O_TRUNC);
    CHECK(fd >= 0);
    CHECK(write(fd, "abc\n", 4) == 4);
    close(fd);
    CHECK(web_token_load(token, sizeof(token)) == WEB_TOKEN_GENERATED);
    unlink(path);

    /* a buffer that can't hold a token is an error, not an overflow */
    char tiny[8];
    CHECK(web_token_load(tiny, sizeof(tiny)) == WEB_TOKEN_NONE);
    CHECK(web_token_load(NULL, 100) == WEB_TOKEN_NONE);
    set_env("ROBOT_WEB_TOKEN_FILE", NULL);
}

static void test_bind(void)
{
    char iface[64];

    /* the loopback interface is called "lo", and has address 127.0.0.1 */
    CHECK(web_resolve_bind("lo", iface, sizeof(iface)) && strcmp(iface, "lo") == 0);
    CHECK(web_resolve_bind("127.0.0.1", iface, sizeof(iface)) && strcmp(iface, "lo") == 0);

    /* anything that matches nothing is an error, never "everywhere" */
    CHECK(!web_resolve_bind("no-such-if0", iface, sizeof(iface)));
    CHECK(!web_resolve_bind("203.0.113.77", iface, sizeof(iface)));
    CHECK(!web_resolve_bind("", iface, sizeof(iface)));
    CHECK(!web_resolve_bind(NULL, iface, sizeof(iface)));
    CHECK(!web_resolve_bind("lo", iface, 1)); /* too small a buffer */
    CHECK(!web_resolve_bind("lo", NULL, 10));
}

int main(void)
{
    test_origin();
    test_bind();
    test_matches();
    test_load();
    printf("test_web_auth: all checks passed\n");
    return 0;
}
