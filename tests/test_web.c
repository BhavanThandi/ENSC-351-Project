/*
 * test_web.c - checks the Web module's message handling without a network:
 * JSON settings (independent fields, validation), the heartbeat timestamp,
 * and the connected-client count that decides when to STOP.
 */
#include <stdio.h>
#include <string.h>

#include "common/time_util.h"
#include "web/web_internal.h"
#include "test_util.h"

static void send_msg(const char *json)
{
    web_handle_message(json, strlen(json));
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
    web_client_opened();
    web_client_closed();
    CHECK(get().timestamp_ns == t1);
}

static void test_client_count(void)
{
    send_msg("{\"type\":\"settings\",\"mode\":\"FOLLOW\"}");
    web_client_opened();
    web_client_opened();
    CHECK(get().mode == WEB_MODE_FOLLOW);

    web_client_closed(); /* one tab left: keep following */
    CHECK(get().mode == WEB_MODE_FOLLOW);

    web_client_closed(); /* last one: STOP */
    CHECK(get().mode == WEB_MODE_STOP);

    web_client_closed(); /* extra close must not underflow the count */
    web_client_opened();
    send_msg("{\"type\":\"settings\",\"mode\":\"FOLLOW\"}");
    web_client_closed();
    CHECK(get().mode == WEB_MODE_STOP);
}

int main(void)
{
    test_settings();
    test_heartbeat();
    test_client_count();
    printf("test_web: all checks passed\n");
    return 0;
}
