/*
 * balance_hw_sim.c - simulated hardware for the host build.
 *
 * The simulated robot (src/balance/sim) advances by however much real time
 * passed since the last IMU read, so the balance thread runs exactly as it
 * would on the board. The robot starts held upright and is let go the first
 * time the motors are switched on, like holding it until it starts balancing.
 *
 * In drive-only mode (ROBOT_DRIVE_ONLY=1) the simulated robot gets stabilizer
 * wheels and starts resting on the front one.
 */
#include <stdio.h>

#include "balance/balance_config.h"
#include "balance/balance_control.h"
#include "balance/hw/balance_hw.h"
#include "balance/sim/robot_sim.h"
#include "common/time_util.h"

#define MAX_STEP_S 0.05 /* don't jump the physics more than this after a stall */
#define SIM_STABILIZER_DEG 8.0

static robot_sim_t s_sim;
static uint64_t s_last_ns;

int bhw_init(void)
{
    robot_sim_params_t p = robot_sim_default_params();
    p.imu_mount_deg = IMU_TILT_OFFSET_DEG; /* mounted like the real IMU */
    double start_tilt = 0.0;
    if (balance_drive_only_requested()) {
        p.stabilizer_deg = SIM_STABILIZER_DEG;
        start_tilt = SIM_STABILIZER_DEG;
    }
    robot_sim_init(&s_sim, &p, start_tilt);
    s_last_ns = time_now_ns();
    printf("[balance] using the SIMULATED robot (host build)%s\n",
           p.stabilizer_deg > 0.0 ? " on stabilizer wheels" : "");
    return 0;
}

unsigned bhw_open_parts(unsigned parts)
{
    /* The simulated robot has no separate devices, so open all of it. */
    return bhw_init() == 0 ? 0u : parts;
}

int bhw_read_imu(imu_sample_t *out)
{
    uint64_t now = time_now_ns();
    double dt = (double)(now - s_last_ns) / (double)NS_PER_SEC;
    s_last_ns = now;
    robot_sim_step(&s_sim, dt < MAX_STEP_S ? dt : MAX_STEP_S);
    robot_sim_read_imu(&s_sim, out);
    return 0;
}

void bhw_read_encoders(int32_t *left, int32_t *right)
{
    robot_sim_read_encoders(&s_sim, left, right);
}

void bhw_set_motors(float left, float right)
{
    if (s_sim.held && (left != 0.0f || right != 0.0f)) {
        robot_sim_release(&s_sim);
    }
    robot_sim_set_motors(&s_sim, left, right);
}

void bhw_set_servo(float deg)
{
    (void)deg; /* no camera in the simulation */
}

void bhw_motors_off(void)
{
    robot_sim_set_motors(&s_sim, 0.0, 0.0);
}

void bhw_cleanup(void)
{
    bhw_motors_off();
}
