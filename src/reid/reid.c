/* Learn the selected person's colours and recover their ID from Vision crops. */
#include "reid/reid.h"

#include <stdio.h>
#include <string.h>

#include "common/module_thread.h"
#include "common/time_util.h"
#include "interfaces/reid_to_vision.h"
#include "interfaces/vision_to_reid.h"
#include "reid/colour_histogram.h"

#define REID_RATE_HZ 30
#define MATCH_THRESHOLD 0.72f
#define MATCH_MARGIN 0.08f
#define UPDATE_WEIGHT 0.10f

typedef struct {
    colour_histogram_t upper;
    colour_histogram_t lower;
} signature_t;

static reid_io_t s_io;
static module_thread_t s_thread;

static bool make_signature(const image_crop_t *crop, signature_t *signature)
{
    size_t row_bytes = (size_t)crop->width * 3u;
    if (crop->pixels == NULL || crop->width == 0 || crop->height < 2 ||
        crop->stride < row_bytes ||
        (size_t)(crop->height - 1u) > (SIZE_MAX - row_bytes) / crop->stride) {
        return false;
    }

    unsigned upper_height = crop->height / 2u;
    signature->upper = colour_histogram(crop->pixels, crop->stride,
                                        crop->width, upper_height);
    signature->lower = colour_histogram(crop->pixels + (size_t)upper_height * crop->stride,
                                        crop->stride, crop->width, crop->height - upper_height);
    return true;
}

static float signature_similarity(const signature_t *a, const signature_t *b)
{
    double score = (histogram_similarity(&a->upper, &b->upper) +
                    histogram_similarity(&a->lower, &b->lower)) / 2.0;
    return (float)fmin(score, 1.0);
}

static void update_reference(signature_t *reference, const signature_t *observed)
{
    for (size_t bin = 0; bin < HISTOGRAM_BINS; ++bin) {
        reference->upper.bins[bin] +=
            UPDATE_WEIGHT * (observed->upper.bins[bin] - reference->upper.bins[bin]);
        reference->lower.bins[bin] +=
            UPDATE_WEIGHT * (observed->lower.bins[bin] - reference->lower.bins[bin]);
    }
}

static void match_candidates(const vision_to_reid_t *frame, const signature_t *reference)
{
    reid_to_vision_t result = {
        .frame = frame->frame,
        .person_id = PERSON_ID_NONE,
        .target_id = frame->target_id,
    };
    float best = -1.0f;
    float runner_up = -1.0f;

    for (uint32_t i = 0; i < frame->count; ++i) {
        const reid_person_t *person = &frame->people[i];
        signature_t candidate;
        if (person->box.id < 1 || !make_signature(&person->crop, &candidate)) {
            continue;
        }

        float score = signature_similarity(reference, &candidate);
        if (score > best) {
            runner_up = best;
            best = score;
            result.person_id = person->box.id;
        } else if (score > runner_up) {
            runner_up = score;
        }
    }

    /* The mailbox keeps only the latest event. Publish the best candidate once. */
    if (result.person_id != PERSON_ID_NONE) {
        result.confidence = best;
        result.is_match = best >= MATCH_THRESHOLD && best - runner_up >= MATCH_MARGIN;
        mailbox_publish(s_io.vision_out, &result);
    }
}

static void *reid_loop(void *arg)
{
    (void)arg;

    periodic_timer_t timer;
    periodic_timer_init(&timer, REID_RATE_HZ);

    uint32_t vision_seq = 0;
    int32_t reference_id = PERSON_ID_NONE;
    bool have_reference = false;
    signature_t reference;

    while (module_thread_should_run(&s_thread)) {
        /* The crop pixels stay valid until Vision publishes
         * VISION_REID_CROP_LIFETIME_FRAMES more frames (vision_to_reid.h). We turn
         * them into signatures right after reading, well inside that window, so no
         * lock on Vision's mailbox is needed. */
        vision_to_reid_t frame;
        if (mailbox_read_latest(s_io.vision_in, &frame, &vision_seq, NULL)) {
            /* A different person was selected: start learning them. A cleared
             * selection (PERSON_ID_NONE) keeps the reference, because Vision may
             * drop the target for a while and the same person can come back. */
            if (frame.target_id >= 1 && frame.target_id != reference_id) {
                reference_id = frame.target_id;
                have_reference = false;
            }
            /* Nothing to match for while Vision has no target. */
            if (reference_id >= 1 && frame.target_id == reference_id && frame.count <= MAX_PEOPLE) {
                const reid_person_t *target = NULL;
                for (uint32_t i = 0; i < frame.count; ++i) {
                    if (frame.people[i].box.id == reference_id) {
                        target = &frame.people[i];
                        break;
                    }
                }

                if (target != NULL) {
                    signature_t observed;
                    if (make_signature(&target->crop, &observed)) {
                        if (!have_reference) {
                            reference = observed;
                            have_reference = true;
                        } else if (signature_similarity(&reference, &observed) >= MATCH_THRESHOLD) {
                            update_reference(&reference, &observed);
                        }
                    }
                } else if (have_reference) {
                    match_candidates(&frame, &reference);
                }
            }
        }

        periodic_timer_wait(&timer);
    }
    return NULL;
}

int reid_init(const reid_io_t *io)
{
    if (io == NULL || io->vision_in == NULL || io->vision_out == NULL ||
        io->vision_in == io->vision_out || io->vision_in->msg_size != sizeof(vision_to_reid_t) ||
        io->vision_out->msg_size != sizeof(reid_to_vision_t)) {
        fprintf(stderr, "[reid] init: invalid mailbox\n");
        return -1;
    }
    s_io = *io;
    return 0;
}

int reid_start(void)
{
    return module_thread_start(&s_thread, "reid", reid_loop, NULL, 0);
}

void reid_stop(void)
{
    module_thread_stop(&s_thread);
}

void reid_cleanup(void)
{
    s_io = (reid_io_t){ 0 };
}
