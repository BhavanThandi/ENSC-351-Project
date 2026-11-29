/*
 * balance_hw_linux.c - the real robot: MPU6050, two DRV8871 motor drivers, Hall
 * encoders, SG90 camera servo. Pins and buses come from balance_config.h.
 */
#include <stdbool.h>
#include <stdio.h>

#include "balance/balance_config.h"
#include "balance/hw/balance_hw.h"
#include "balance/hw/encoder.h"
#include "balance/hw/mpu6050.h"
#include "balance/hw/pwm.h"

static mpu6050_t s_imu = { .fd = -1 };
static pwm_t s_left_a = { .duty_fd = -1 }, s_left_b = { .duty_fd = -1 };
static pwm_t s_right_a = { .duty_fd = -1 }, s_right_b = { .duty_fd = -1 };
static pwm_t s_servo = { .duty_fd = -1 };
static bool s_encoders_open = false;

/*
 * One DRV8871 per motor, A = IN1, B = IN2:
 *   IN1 high, IN2 low -> forward    IN1 low, IN2 high -> backward
 *   both high -> brake              both low -> coast (and the chip sleeps after 1 ms)
 * PWM with drive/brake ("slow decay"): hold one input high and PWM the other, so the
 * off part of each period brakes instead of coasting. With drive/coast at 20 kHz the
 * motor current dies in every gap and the wheels didn't turn at all even at 40%
 * (bench test 2026-11-28); with drive/brake the speed follows the duty.
 * Forward cmd c: IN1 = 100 %, IN2 = (1 - c). cmd 0 = both high = brake.
 * The high side is set first, so switching direction passes through brake, never
 * through coast or a short.
 */
static void drive_motor(pwm_t *a, pwm_t *b, float cmd)
{
    if (cmd >= 0.0f) {
        pwm_set_duty(a, 1.0f);
        pwm_set_duty(b, 1.0f - cmd);
    } else {
        pwm_set_duty(b, 1.0f);
        pwm_set_duty(a, 1.0f + cmd);
    }
}

/* Open one PWM output unless it's already open. */
static int open_pwm(pwm_t *pwm, int chip, int channel, uint32_t freq_hz)
{
    return pwm->duty_fd >= 0 ? 0 : pwm_open(pwm, chip, channel, freq_hz);
}

static int open_imu(void)
{
    if (s_imu.fd >= 0) {
        return 0;
    }
    if (mpu6050_open(&s_imu, IMU_I2C_DEVICE, IMU_I2C_ADDR) != 0) {
        fprintf(stderr, "[balance] IMU not opened: check IMU_I2C_DEVICE (%s) and IMU_I2C_ADDR (0x%02x); "
                        "`sudo i2cdetect -y -r 1` should show it\n",
                IMU_I2C_DEVICE, (unsigned)IMU_I2C_ADDR);
        return -1;
    }
    return 0;
}

static int open_motors(void)
{
    /* Try all four so every bad channel gets reported. pwm_open starts each at 0 duty. */
    int bad = 0;
    bad |= open_pwm(&s_left_a, MOTOR_LEFT_A_CHIP, MOTOR_LEFT_A_CHANNEL, MOTOR_PWM_FREQ_HZ);
    bad |= open_pwm(&s_left_b, MOTOR_LEFT_B_CHIP, MOTOR_LEFT_B_CHANNEL, MOTOR_PWM_FREQ_HZ);
    bad |= open_pwm(&s_right_a, MOTOR_RIGHT_A_CHIP, MOTOR_RIGHT_A_CHANNEL, MOTOR_PWM_FREQ_HZ);
    bad |= open_pwm(&s_right_b, MOTOR_RIGHT_B_CHIP, MOTOR_RIGHT_B_CHANNEL, MOTOR_PWM_FREQ_HZ);
    if (bad != 0) {
        fprintf(stderr, "[balance] motors not opened: check MOTOR_*_CHIP/CHANNEL and that the PWM "
                        "overlays are loaded (`ls /sys/class/pwm`)\n");
        return -1;
    }
    return 0;
}

static int open_servo(void)
{
    if (s_servo.duty_fd >= 0) {
        return 0;
    }
    if (pwm_open(&s_servo, SERVO_PWM_CHIP, SERVO_PWM_CHANNEL, SERVO_PWM_FREQ_HZ) != 0) {
        fprintf(stderr, "[balance] servo not opened: check SERVO_PWM_CHIP/CHANNEL and its PWM overlay\n");
        return -1;
    }
    bhw_set_servo(0.0f);
    return 0;
}

static int open_encoders(void)
{
    if (s_encoders_open) {
        return 0;
    }
    const encoder_pins_t left = { ENCODER_LEFT_CHIP, ENCODER_LEFT_A_LINE, ENCODER_LEFT_B_LINE };
    const encoder_pins_t right = { ENCODER_RIGHT_CHIP, ENCODER_RIGHT_A_LINE, ENCODER_RIGHT_B_LINE };
    if (encoders_open(&left, &right) != 0) {
        fprintf(stderr, "[balance] encoders not opened: check ENCODER_*_CHIP/LINE (`gpioinfo`); "
                        "A and B of one wheel must be on the same chip\n");
        return -1;
    }
    s_encoders_open = true;
    return 0;
}

unsigned bhw_open_parts(unsigned parts)
{
    unsigned failed = 0;
    if ((parts & BHW_IMU) && open_imu() != 0) {
        failed |= BHW_IMU;
    }
    if ((parts & BHW_MOTORS) && open_motors() != 0) {
        failed |= BHW_MOTORS;
    }
    if ((parts & BHW_SERVO) && open_servo() != 0) {
        failed |= BHW_SERVO;
    }
    if ((parts & BHW_ENCODERS) && open_encoders() != 0) {
        failed |= BHW_ENCODERS;
    }
    return failed;
}

int bhw_init(void)
{
    if (bhw_open_parts(BHW_ALL) != 0) {
        fprintf(stderr, "[balance] hardware init failed; check pins/buses in balance_config.h\n");
        bhw_cleanup();
        return -1;
    }
    return 0;
}

int bhw_read_imu(imu_sample_t *out)
{
    return mpu6050_read(&s_imu, out->accel_g, out->gyro_dps);
}

void bhw_read_encoders(int32_t *left, int32_t *right)
{
    int32_t l = 0, r = 0;
    if (s_encoders_open) {
        encoders_read(&l, &r);
    }
    *left = (int32_t)(ENCODER_LEFT_SIGN * (float)l);
    *right = (int32_t)(ENCODER_RIGHT_SIGN * (float)r);
}

void bhw_set_motors(float left, float right)
{
    drive_motor(&s_left_a, &s_left_b, MOTOR_LEFT_SIGN * left);
    drive_motor(&s_right_a, &s_right_b, MOTOR_RIGHT_SIGN * right);
}

void bhw_set_servo(float deg)
{
    float us = SERVO_CENTER_US + SERVO_SIGN * deg * SERVO_US_PER_DEG;
    pwm_set_pulse_ns(&s_servo, (uint32_t)(us * 1000.0f));
}

void bhw_motors_off(void)
{
    /* both inputs low = coast (the DRV8871 then sleeps); also what a crashed run leaves */
    pwm_set_duty(&s_left_a, 0.0f);
    pwm_set_duty(&s_left_b, 0.0f);
    pwm_set_duty(&s_right_a, 0.0f);
    pwm_set_duty(&s_right_b, 0.0f);
}

void bhw_cleanup(void)
{
    bhw_motors_off();
    if (s_encoders_open) {
        encoders_close();
        s_encoders_open = false;
    }
    pwm_close(&s_left_a);
    pwm_close(&s_left_b);
    pwm_close(&s_right_a);
    pwm_close(&s_right_b);
    pwm_close(&s_servo);
    mpu6050_close(&s_imu);
}
