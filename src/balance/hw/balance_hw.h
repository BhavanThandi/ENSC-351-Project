/*
 * balance_hw.h - the hardware Balance talks to, behind one small interface.
 *
 * Two implementations, picked at build time (CMake option BALANCE_HW):
 *   linux - the real robot: MPU6050 over I2C, PWM motors and servo, GPIO encoders.
 *           Default for the BeagleY-AI cross build.
 *   sim   - a simulated robot (src/balance/sim) running in real time. Default for
 *           the host build, so `robot` and balance_demo run on a PC.
 *
 * Everything returns raw-ish sensor units; axis selection, signs and offsets
 * from balance_config.h are applied by the controller, not here.
 */
#ifndef BALANCE_HW_BALANCE_HW_H
#define BALANCE_HW_BALANCE_HW_H

#include <stdint.h>

typedef struct {
    float accel_g[3];  /* x, y, z in g */
    float gyro_dps[3]; /* x, y, z in deg/s, bias NOT removed */
} imu_sample_t;

/* Open every device. Returns 0 on success, -1 on failure (with a message on stderr). */
int bhw_init(void);

/* Parts for bhw_open_parts(). */
#define BHW_IMU      (1u << 0)
#define BHW_MOTORS   (1u << 1)
#define BHW_SERVO    (1u << 2)
#define BHW_ENCODERS (1u << 3)
#define BHW_ALL      (BHW_IMU | BHW_MOTORS | BHW_SERVO | BHW_ENCODERS)

/*
 * Open only some devices (balance_hwcheck uses this so one wrong pin number
 * doesn't block checking the other parts). Each part is tried on its own and
 * parts already open are left alone. Returns the parts that FAILED (0 = all
 * opened), with a message on stderr naming the balance_config.h values to
 * check. Close with bhw_cleanup(). Calls that use a part that isn't open do
 * nothing (encoders read as 0).
 */
unsigned bhw_open_parts(unsigned parts);

/* Read the IMU. Returns 0 on success, -1 on a failed read. */
int bhw_read_imu(imu_sample_t *out);

/* Cumulative encoder counts since startup, + = wheel rolling forward
 * (ENCODER_*_SIGN already applied). */
void bhw_read_encoders(int32_t *left, int32_t *right);

/* Motor commands, -1..1, + = forward (MOTOR_*_SIGN applied inside). */
void bhw_set_motors(float left, float right);

/* Camera servo angle relative to the robot body, degrees, + = up. */
void bhw_set_servo(float deg);

/* Motors off immediately (brake). Safe to call any time, even after a failed init. */
void bhw_motors_off(void);

/* Motors off and close everything. */
void bhw_cleanup(void);

#endif /* BALANCE_HW_BALANCE_HW_H */
