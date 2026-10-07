/*
 * test_mailbox.c - checks the latest-value mailbox, including that a reader
 * never sees a half-written struct while another thread publishes.
 */
#include <pthread.h>
#include <stdio.h>
#include <string.h>

#include "common/mailbox.h"
#include "test_util.h"

typedef struct {
    uint32_t values[32]; /* the publisher writes the same number into every slot */
} test_msg_t;

#define STRESS_PUBLISHES 200000u

static void fill(test_msg_t *m, uint32_t v)
{
    for (size_t i = 0; i < sizeof(m->values) / sizeof(m->values[0]); i++) {
        m->values[i] = v;
    }
}

static void test_basic(void)
{
    mailbox_t mb;
    CHECK(mailbox_init(&mb, sizeof(test_msg_t)) == 0);

    uint32_t seq = 0;
    test_msg_t out;
    fill(&out, 1234);

    /* nothing published yet: no data, out untouched */
    CHECK(!mailbox_read_latest(&mb, &out, &seq, NULL));
    CHECK(out.values[0] == 1234);

    test_msg_t in;
    fill(&in, 7);
    mailbox_publish(&mb, &in);

    uint64_t ts = 0;
    CHECK(mailbox_read_latest(&mb, &out, &seq, &ts));
    CHECK(out.values[0] == 7 && out.values[31] == 7);
    CHECK(ts != 0);

    /* same value again: not new, but still copied */
    fill(&out, 0);
    CHECK(!mailbox_read_latest(&mb, &out, &seq, NULL));
    CHECK(out.values[0] == 7);

    /* only the newest value is kept */
    fill(&in, 8);
    mailbox_publish(&mb, &in);
    fill(&in, 9);
    mailbox_publish(&mb, &in);
    CHECK(mailbox_read_latest(&mb, &out, &seq, NULL));
    CHECK(out.values[0] == 9);

    /* a second reader has its own bookmark */
    uint32_t other_seq = 0;
    CHECK(mailbox_read_latest(&mb, &out, &other_seq, NULL));
    CHECK(!mailbox_read_latest(&mb, &out, &seq, NULL));

    mailbox_destroy(&mb);
}

static void *publisher(void *arg)
{
    mailbox_t *mb = arg;
    test_msg_t msg;
    for (uint32_t v = 1; v <= STRESS_PUBLISHES; v++) {
        fill(&msg, v);
        mailbox_publish(mb, &msg);
    }
    return NULL;
}

static void test_threads(void)
{
    mailbox_t mb;
    CHECK(mailbox_init(&mb, sizeof(test_msg_t)) == 0);

    pthread_t thread;
    CHECK(pthread_create(&thread, NULL, publisher, &mb) == 0);

    uint32_t seq = 0;
    uint32_t last_value = 0;
    test_msg_t out;
    while (last_value < STRESS_PUBLISHES) {
        if (!mailbox_read_latest(&mb, &out, &seq, NULL)) {
            continue;
        }
        for (size_t i = 1; i < sizeof(out.values) / sizeof(out.values[0]); i++) {
            CHECK(out.values[i] == out.values[0]); /* no torn reads */
        }
        CHECK(out.values[0] > last_value);         /* values only move forward */
        last_value = out.values[0];
    }

    pthread_join(thread, NULL);
    mailbox_destroy(&mb);
}

int main(void)
{
    test_basic();
    test_threads();
    printf("test_mailbox: all passed\n");
    return 0;
}
