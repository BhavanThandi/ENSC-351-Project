/*
 * fake_inputs.c - fake user inputs: voice_to_behaviour, controller_to_behaviour.
 */
#include <math.h>
#include <string.h>

#include "common/time_util.h"
#include "fake.h"
#include "fake_scene.h"

/* ---- voice_to_behaviour -------------------------------------------------- */

#define VOICE_PERIOD_S 5

bool fake_voice_to_behaviour(uint32_t tick, voice_to_behaviour_t *out)
{
    static const voice_command_t sequence[] = {
        VOICE_CMD_FOLLOW, VOICE_CMD_STAY, VOICE_CMD_FOLLOW, VOICE_CMD_STOP,
    };
    const uint32_t ticks_per_cmd = VOICE_PERIOD_S * FAKE_RATE_VOICE_TO_BEHAVIOUR;

    /* fire half-way through each period, so the first command comes at 2.5 s */
    if (tick % ticks_per_cmd != ticks_per_cmd / 2) {
        return false;
    }
    uint32_t n = tick / ticks_per_cmd;

    memset(out, 0, sizeof(*out));
    out->timestamp_ns = time_now_ns();
    out->command = sequence[n % (sizeof(sequence) / sizeof(sequence[0]))];
    out->confidence = 0.7f + 0.05f * (float)(n % 5); /* 0.70 .. 0.90 */
    return true;
}

/* ---- controller_to_behaviour --------------------------------------------- */

bool fake_controller_to_behaviour(uint32_t tick, controller_to_behaviour_t *out)
{
    double t = (double)tick / FAKE_RATE_CONTROLLER_TO_BEHAVIOUR;
    double cycle = fmod(t, 20.0);

    if (cycle >= 15.0 && cycle < 17.0) {
        return false; /* silent: Behaviour should notice the data going stale */
    }

    memset(out, 0, sizeof(*out));
    out->timestamp_ns = time_now_ns();
    out->connected = !(cycle >= 17.0 && cycle < 18.0);
    if (!out->connected) {
        return true;
    }
    out->left_x = 0.2f * (float)fake_wave(t, 4.0);
    out->left_y = 0.5f * (float)fake_wave(t, 6.0);
    out->right_x = 0.0f;
    out->right_y = 0.3f * (float)fake_wave(t + 1.5, 6.0);
    if (fmod(t, 3.0) < 0.2) {
        out->buttons |= CTRL_BTN_SOUTH;
    }
    return true;
}
