/* Feed fake Vision crops through the real Re-ID worker and read its results. */
#include <inttypes.h>

#include "common/time_util.h"
#include "fake.h"
#include "reid/reid.h"
#include "test_util.h"

static reid_to_vision_t expect_result(mailbox_t *mailbox, uint32_t *sequence, uint32_t frame)
{
    uint64_t deadline = time_now_ms() + 1000;
    reid_to_vision_t result;
    while (time_now_ms() < deadline) {
        if (mailbox_read_latest(mailbox, &result, sequence, NULL)) {
            CHECK(result.frame == frame);
            return result;
        }
        time_sleep_ms(5);
    }
    CHECK(false);
    return (reid_to_vision_t){ 0 };
}

int main(void)
{
    mailbox_t vision;
    mailbox_t matches;
    CHECK(mailbox_init(&vision, sizeof(vision_to_reid_t)) == 0);
    CHECK(mailbox_init(&matches, sizeof(reid_to_vision_t)) == 0);
    const reid_io_t io = { .vision_in = &vision, .vision_out = &matches };
    CHECK(reid_init(&io) == 0);
    CHECK(reid_start() == 0);

    vision_to_reid_t seen;
    CHECK(fake_vision_to_reid(30, &seen));
    CHECK(seen.count >= 2);
    CHECK(seen.people[0].box.id == seen.target_id);

    /* Give the worker time to learn the selected person. */
    mailbox_publish(&vision, &seen);
    time_sleep_ms(150);

    vision_to_reid_t lost = {
        .frame = seen.frame + 1,
        .target_id = seen.target_id,
        .count = 1,
        .people = { seen.people[1] },
    };
    mailbox_publish(&vision, &lost);
    uint32_t sequence = 0;
    reid_to_vision_t result = expect_result(&matches, &sequence, lost.frame);
    CHECK(result.target_id == seen.target_id);
    CHECK(result.person_id == lost.people[0].box.id);
    CHECK(!result.is_match);
    printf("Distractor ID %" PRId32 " rejected (score %.3f)\n",
           result.person_id, (double)result.confidence);

    vision_to_reid_t returned = lost;
    ++returned.frame;
    returned.people[1] = seen.people[0];
    returned.people[1].box.id = 42;
    returned.count = 2;
    mailbox_publish(&vision, &returned);
    result = expect_result(&matches, &sequence, returned.frame);
    CHECK(result.target_id == seen.target_id);
    CHECK(result.person_id == 42 && result.is_match && result.confidence > 0.99f);
    printf("Target ID %" PRId32 " recovered as ID %" PRId32 " (score %.3f)\n",
           result.target_id, result.person_id, (double)result.confidence);

    /* A second visually identical candidate makes the result ambiguous. */
    ++returned.frame;
    returned.people[0] = returned.people[1];
    returned.people[0].box.id = 43;
    mailbox_publish(&vision, &returned);
    result = expect_result(&matches, &sequence, returned.frame);
    CHECK(!result.is_match);
    puts("Ambiguous match rejected");

    /* Clear the selection, then select someone whose crop is absent. */
    vision_to_reid_t cleared = {
        .frame = returned.frame + 1,
        .target_id = PERSON_ID_NONE,
    };
    mailbox_publish(&vision, &cleared);
    time_sleep_ms(150);
    returned.frame = cleared.frame + 1;
    mailbox_publish(&vision, &returned);
    time_sleep_ms(150);
    CHECK(!mailbox_read_latest(&matches, &result, &sequence, NULL));
    puts("Clearing selection discarded the reference");

    reid_stop();
    reid_cleanup();
    mailbox_destroy(&matches);
    mailbox_destroy(&vision);
    puts("PASS: Re-ID mailbox test");
    return 0;
}
