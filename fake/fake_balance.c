/*
 * fake_balance.c - fake Balance output (balance_to_behaviour) and fake
 * Behaviour output (behaviour_to_balance), so Balance can be tested alone.
 */
#include <math.h>
#include <string.h>

#include "common/time_util.h"
#include "fake.h"
#include "fake_scene.h"

/* ---- balance_to_behaviour ------------------------------------------------ */

bool fake_balance_to_behaviour(uint32_t tick, balance_to_behaviour_t *out)
{
    double t = (double)tick / FAKE_RATE_BALANCE_TO_BEHAVIOUR;

    memset(out, 0, sizeof(*out));
    out->timestamp_ns = time_now_ns();
    out->fallen = fmod(t, 60.0) >= 50.0 && fmod(t, 60.0) < 52.0;
    if (out->fallen) {
        out->tilt_deg = 75.0f; /* lying on its face, wheels stopped */
        return true;
    }

    /* slow rocking plus a little fast wobble */
    out->tilt_deg = (float)(2.0 * fake_wave(t, 0.67) + 0.3 * fake_wave(t, 0.14));
    float speed = 0.3f * (float)fake_wave(t, 6.0);
    float turn = 0.05f * (float)fake_wave(t, 4.0);
    out->left_wheel_mps = speed - turn;
    out->right_wheel_mps = speed + turn;
    return true;
}

/* ---- behaviour_to_balance ------------------------------------------------ */

bool fake_behaviour_to_balance(uint32_t tick, behaviour_to_balance_t *out)
{
    double t = (double)tick / FAKE_RATE_BEHAVIOUR_TO_BALANCE;

    memset(out, 0, sizeof(*out));
    out->timestamp_ns = time_now_ns();
    out->enable = t >= 1.0; /* motors off for the first second, like a real startup */
    if (out->enable) {
        out->forward_speed_mps = 0.3f * (float)fake_wave(t, 10.0);
        out->turn_rate_dps = 30.0f * (float)fake_wave(t, 7.0);
        out->camera_pitch_deg = 5.0f * (float)fake_wave(t, 9.0);
    }
    return true;
}
