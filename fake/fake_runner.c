/*
 * fake_runner.c - background threads that publish fake data into mailboxes.
 */
#include <stdio.h>
#include <string.h>

#include "common/module_thread.h"
#include "common/time_util.h"
#include "fake.h"

/* Big enough (and aligned) for any interface struct. */
typedef union {
    vision_to_behaviour_t vision_to_behaviour;
    behaviour_to_balance_t behaviour_to_balance;
    balance_to_behaviour_t balance_to_behaviour;
    vision_to_web_t vision_to_web;
    web_to_vision_t web_to_vision;
    vision_to_reid_t vision_to_reid;
    reid_to_vision_t reid_to_vision;
    web_to_behaviour_t web_to_behaviour;
    voice_to_behaviour_t voice_to_behaviour;
    controller_to_behaviour_t controller_to_behaviour;
} any_msg_t;

/* Adapters so every generator fits one function-pointer type. */
static bool gen_vision_to_behaviour(uint32_t n, any_msg_t *m) { return fake_vision_to_behaviour(n, &m->vision_to_behaviour); }
static bool gen_behaviour_to_balance(uint32_t n, any_msg_t *m) { return fake_behaviour_to_balance(n, &m->behaviour_to_balance); }
static bool gen_balance_to_behaviour(uint32_t n, any_msg_t *m) { return fake_balance_to_behaviour(n, &m->balance_to_behaviour); }
static bool gen_vision_to_web(uint32_t n, any_msg_t *m) { return fake_vision_to_web(n, &m->vision_to_web); }
static bool gen_web_to_vision(uint32_t n, any_msg_t *m) { return fake_web_to_vision(n, &m->web_to_vision); }
static bool gen_vision_to_reid(uint32_t n, any_msg_t *m) { return fake_vision_to_reid(n, &m->vision_to_reid); }
static bool gen_reid_to_vision(uint32_t n, any_msg_t *m) { return fake_reid_to_vision(n, &m->reid_to_vision); }
static bool gen_web_to_behaviour(uint32_t n, any_msg_t *m) { return fake_web_to_behaviour(n, &m->web_to_behaviour); }
static bool gen_voice_to_behaviour(uint32_t n, any_msg_t *m) { return fake_voice_to_behaviour(n, &m->voice_to_behaviour); }
static bool gen_controller_to_behaviour(uint32_t n, any_msg_t *m) { return fake_controller_to_behaviour(n, &m->controller_to_behaviour); }

static const struct {
    const char *name;
    size_t size;
    uint32_t rate_hz;
    bool (*gen)(uint32_t tick, any_msg_t *out);
} IFACES[FAKE_IFACE_COUNT] = {
    [FAKE_VISION_TO_BEHAVIOUR] = { "vision_to_behaviour", sizeof(vision_to_behaviour_t), FAKE_RATE_VISION_TO_BEHAVIOUR, gen_vision_to_behaviour },
    [FAKE_BEHAVIOUR_TO_BALANCE] = { "behaviour_to_balance", sizeof(behaviour_to_balance_t), FAKE_RATE_BEHAVIOUR_TO_BALANCE, gen_behaviour_to_balance },
    [FAKE_BALANCE_TO_BEHAVIOUR] = { "balance_to_behaviour", sizeof(balance_to_behaviour_t), FAKE_RATE_BALANCE_TO_BEHAVIOUR, gen_balance_to_behaviour },
    [FAKE_VISION_TO_WEB] = { "vision_to_web", sizeof(vision_to_web_t), FAKE_RATE_VISION_TO_WEB, gen_vision_to_web },
    [FAKE_WEB_TO_VISION] = { "web_to_vision", sizeof(web_to_vision_t), FAKE_RATE_WEB_TO_VISION, gen_web_to_vision },
    [FAKE_VISION_TO_REID] = { "vision_to_reid", sizeof(vision_to_reid_t), FAKE_RATE_VISION_TO_REID, gen_vision_to_reid },
    [FAKE_REID_TO_VISION] = { "reid_to_vision", sizeof(reid_to_vision_t), FAKE_RATE_REID_TO_VISION, gen_reid_to_vision },
    [FAKE_WEB_TO_BEHAVIOUR] = { "web_to_behaviour", sizeof(web_to_behaviour_t), FAKE_RATE_WEB_TO_BEHAVIOUR, gen_web_to_behaviour },
    [FAKE_VOICE_TO_BEHAVIOUR] = { "voice_to_behaviour", sizeof(voice_to_behaviour_t), FAKE_RATE_VOICE_TO_BEHAVIOUR, gen_voice_to_behaviour },
    [FAKE_CONTROLLER_TO_BEHAVIOUR] = { "controller_to_behaviour", sizeof(controller_to_behaviour_t), FAKE_RATE_CONTROLLER_TO_BEHAVIOUR, gen_controller_to_behaviour },
};

typedef struct {
    fake_iface_t iface;
    mailbox_t *mb;
    module_thread_t thread;
} fake_slot_t;

static fake_slot_t s_slots[FAKE_IFACE_COUNT];

static void *fake_loop(void *arg)
{
    fake_slot_t *slot = arg;
    periodic_timer_t timer;
    periodic_timer_init(&timer, IFACES[slot->iface].rate_hz);

    for (uint32_t tick = 0; module_thread_should_run(&slot->thread); tick++) {
        any_msg_t msg;
        memset(&msg, 0, sizeof(msg));
        if (IFACES[slot->iface].gen(tick, &msg)) {
            mailbox_publish(slot->mb, &msg);
        }
        periodic_timer_wait(&timer);
    }
    return NULL;
}

int fake_start(fake_iface_t iface, mailbox_t *mb)
{
    if ((int)iface < 0 || iface >= FAKE_IFACE_COUNT || mb == NULL) {
        return -1;
    }
    if (mb->msg_size != IFACES[iface].size) {
        fprintf(stderr, "[fake] %s: mailbox was set up for %zu-byte messages, expected %zu\n",
                IFACES[iface].name, mb->msg_size, IFACES[iface].size);
        return -1;
    }

    fake_slot_t *slot = &s_slots[iface];
    slot->iface = iface;
    slot->mb = mb;
    return module_thread_start(&slot->thread, IFACES[iface].name, fake_loop, slot, 0);
}

void fake_stop_all(void)
{
    for (int i = 0; i < FAKE_IFACE_COUNT; i++) {
        module_thread_stop(&s_slots[i].thread);
    }
}

const char *fake_iface_name(fake_iface_t iface)
{
    if ((int)iface < 0 || iface >= FAKE_IFACE_COUNT) {
        return "?";
    }
    return IFACES[iface].name;
}
