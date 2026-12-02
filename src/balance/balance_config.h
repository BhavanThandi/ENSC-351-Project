/*
 * balance_config.h - every number the Balance module depends on.
 *
 * Three kinds of values live here:
 *   HARDWARE  - pins, buses, directions. Set these when the robot is wired.
 *   ROBOT     - physical measurements (wheel size, encoder counts).
 *   TUNING    - controller gains and limits. The defaults keep the simulated
 *               robot (src/balance/sim) upright; the real robot WILL need
 *               retuning (see src/balance/README.md for the procedure).
 *
 * Sign conventions (match include/interfaces/):
 *   tilt  + = leaning forward          motor command + = drive forward
 *   turn  + = left (counter-clockwise from above)
 *   camera pitch + = up
 */
#ifndef BALANCE_BALANCE_CONFIG_H
#define BALANCE_BALANCE_CONFIG_H

/* ---- Loop timing ------------------------------------------------------------ */

#define BALANCE_RATE_HZ 200        /* inner (balance) loop */
#define BALANCE_SPEED_LOOP_DIV 4   /* outer (speed) loop runs every 4th tick = 50 Hz */
#define BALANCE_RT_PRIORITY 80     /* SCHED_FIFO priority, 1..99 */

/*
 * ---- BeagleY-AI header pin map --------------------------------------------------
 *
 * Header pin  GPIO    Function          Wire to
 *   1         3.3V    power             MPU6050 VCC, both encoder VCCs (NOT 5V)
 *   3         GPIO2   I2C1 SDA          MPU6050 SDA
 *   5         GPIO3   I2C1 SCL          MPU6050 SCL
 *  10         GPIO15  EHRPWM0_A         left DRV8871 IN1   (since the 2026-11-30 re-wiring;
 *   8         GPIO14  EHRPWM0_B         left DRV8871 IN2    direction fixed by MOTOR_*_SIGN)
 *  31         GPIO6   EHRPWM1_A         right DRV8871 IN1
 *  33         GPIO13  EHRPWM1_B         right DRV8871 IN2
 *  12         GPIO18  ECAP2 APWM        SG90 camera tilt servo (dropped: camera mounted fixed)
 *  16         GPIO23  input             right encoder A
 *  18         GPIO24  input             right encoder B
 *  37         GPIO26  input             left encoder A
 *  13         GPIO27  input             left encoder B
 *  (reserved, not used by the final robot: an MCP3208 ADC on SPI0)
 *  23         GPIO11  SPI0 SCLK         MCP3208 CLK  (/dev/spidev0.0)
 *  19         GPIO10  SPI0 MOSI         MCP3208 DIN
 *  21         GPIO9   SPI0 MISO         MCP3208 DOUT
 *  24         GPIO8   SPI0 CE0          MCP3208 CS
 *   6, 9, ... GND                       MPU6050, both DRV8871, encoder, servo and MCP3208 grounds
 *                                       (the battery negative must join this ground too)
 *
 * Each motor uses the A and B outputs of one ePWM module, which share a period
 * (both 20 kHz). The servo needs 50 Hz, so it gets its own eCAP output.
 * spidev0 is bit-banged on GPIO7-11, so it doesn't clash with the PWM pins; don't
 * load a hardware SPI overlay, which would take over GPIO6/13/14/15/18.
 *
 * Enable the PWM pins in /boot/firmware/extlinux/extlinux.conf (one line, then reboot):
 *   fdtoverlays /overlays/k3-am67a-beagley-ai-pwm-epwm0-gpio15-gpio14.dtbo /overlays/k3-am67a-beagley-ai-pwm-epwm1-gpio6-gpio13.dtbo /overlays/k3-am67a-beagley-ai-pwm-ecap2-gpio18.dtbo
 * (check the names with `ls /boot/firmware/overlays | grep pwm`; keep any overlays
 * already on that line.)
 */

/* ---- HARDWARE: IMU (MPU6050 on I2C) ------------------------------------------ */

/* I2C1 on header pins 3/5. Check with `sudo i2cdetect -y -r 1` (look for 68). */
#define IMU_I2C_DEVICE "/dev/i2c-1"
#define IMU_I2C_ADDR 0x68 /* 0x69 if the AD0 pin is pulled high */

/*
 * Which IMU axes measure tilt. Depends on how the board is mounted.
 * Verify by hand after wiring: lean the robot forward and the reported tilt
 * must go positive; rotate it forward and the gyro rate must be positive.
 * Default: chip x axis points forward, z up, y to the left.
 */
#define IMU_GYRO_AXIS 1          /* 0 = x, 1 = y, 2 = z: the axis tilt rotates about */
#define IMU_GYRO_SIGN 1.0f
#define IMU_ACCEL_FWD_AXIS 0     /* axis pointing forward */
#define IMU_ACCEL_FWD_SIGN -1.0f /* leaning forward makes gravity show up as -x */
#define IMU_ACCEL_UP_AXIS 2      /* axis pointing up */

/* Tilt reading when the robot is truly balanced (IMU not mounted perfectly level).
 * 2026-11-30, held by hand at the balance point: -1.4. 2026-12-01 after fitting the
 * foot, on a smooth floor: it drifted forward ~0.35 m, then held still while reporting
 * -2.0 deg (the speed loop leaning it back), so the balance point is 2.0 further back.
 * To fine-tune: let it settle, read the steady tilt in `balance_demo 0 hold`, and add it
 * here (drifting forward = make this more negative). */
#define IMU_TILT_OFFSET_DEG -3.4f

/* ---- HARDWARE: motors (one DRV8871 per motor, A = IN1, B = IN2) --------------- */

/* sysfs PWM: /sys/class/pwm/pwmchip<chip>/pwm<channel>. Channel 0 = A, 1 = B.
 * The chip numbers depend on probe order. `ls -l /sys/class/pwm/` shows which
 * pwmchip is which: 23000000.pwm = ePWM0, 23010000.pwm = ePWM1, and the servo is
 * the remaining eCAP chip (a 231x0000 address, npwm = 1).
 * Read from the board 2026-11-16: pwmchip3 = 23000000 (ePWM0), pwmchip4 = 23010000
 * (ePWM1), pwmchip2 = 23120000 (eCAP2). */
#define MOTOR_PWM_FREQ_HZ 20000 /* DRV8871 takes up to 200 kHz; 20 kHz is above hearing */
/* Swapped 2026-11-28: on the mounted chassis ePWM1 (pins 31/33) drove the robot's
 * LEFT wheel and ePWM0 (pins 10/8) the RIGHT one.
 * Swapped back 2026-11-30 after final assembly in the box: chip 4 (ePWM1) at +0.2 now
 * turned the RIGHT wheel backward (right encoder -1370) and chip 3 (ePWM0) the LEFT
 * wheel backward (left encoder -1322), so left = chip 3, right = chip 4, signs -1. */
#define MOTOR_LEFT_A_CHIP 3
#define MOTOR_LEFT_A_CHANNEL 0
#define MOTOR_LEFT_B_CHIP 3
#define MOTOR_LEFT_B_CHANNEL 1
#define MOTOR_RIGHT_A_CHIP 4
#define MOTOR_RIGHT_A_CHANNEL 0
#define MOTOR_RIGHT_B_CHIP 4
#define MOTOR_RIGHT_B_CHANNEL 1

/* Flip to -1 if a wheel spins backwards for a positive command. Bench test 2026-11-28
 * (before the swap): ePWM0 at +0.2 with sign +1 rolled the right wheel forward (+1257
 * counts); ePWM1 at +0.2 with sign -1 rolled the left wheel backward (-1132). */
#define MOTOR_LEFT_SIGN -1.0f  /* -1 since the 2026-11-30 re-wiring (see the chips above) */
#define MOTOR_RIGHT_SIGN -1.0f

/* Duty below which the motor doesn't turn (gearbox friction). The controller adds
 * this so small commands still move the wheels. Measured 2026-11-28, wheels in the
 * air, 3S LiPo, 1 s per step: left starts between 0.04 and 0.06 (still at 0.04),
 * right already creeps at 0.02. One value for both, so just under the left's start. */
#define MOTOR_DEADBAND 0.04f

/* ---- HARDWARE: wheel encoders (Hall A/B, GPIO character device) -------------- */

/* Left: GPIO26 (A, pin 37), GPIO27 (B, pin 13). Right: GPIO23 (A, pin 16), GPIO24 (B, pin 18).
 * (Swapped 2026-11-28: on the mounted chassis the robot's left wheel is wired to GPIO26/27.)
 * From `gpioinfo GPIO23` (etc.; libgpiod v2 has no gpiofind) on the board 2026-11-16.
 * A and B of one wheel must be on the same chip. */
#define ENCODER_LEFT_CHIP "/dev/gpiochip2"
#define ENCODER_LEFT_A_LINE 36
#define ENCODER_LEFT_B_LINE 33
#define ENCODER_RIGHT_CHIP "/dev/gpiochip1"
#define ENCODER_RIGHT_A_LINE 7
#define ENCODER_RIGHT_B_LINE 10

/* Flip to -1 if a wheel counts down when it rolls forward. Checked 2026-11-28 on the
 * mounted chassis, after the pin swap above: left 5 turns forward = +7180 and one turn
 * = +1451; right one turn forward = -1432 with sign +1, so flipped to -1
 * (docs/ms2/enc_swap_check.txt, enc_right_check.txt). */
#define ENCODER_LEFT_SIGN -1.0f
#define ENCODER_RIGHT_SIGN -1.0f

/* ---- HARDWARE: camera tilt servo (SG90) --------------------------------------- */

#define SERVO_PWM_CHIP 2
#define SERVO_PWM_CHANNEL 0
#define SERVO_PWM_FREQ_HZ 50
#define SERVO_CENTER_US 1500.0f  /* pulse width for camera level with the body */
#define SERVO_US_PER_DEG 11.11f  /* ~1000 us per 90 deg on an SG90 */
#define SERVO_MAX_DEG 60.0f      /* mechanical limit either way */
#define SERVO_SIGN 1.0f          /* flip if + makes the camera look down */

/* ---- ROBOT: physical measurements --------------------------------------------- */

#define WHEEL_DIAMETER_M 0.065f
#define WHEEL_TRACK_M 0.17f /* distance between the two wheels' contact points */

/* Encoder counts per wheel revolution with full quadrature decoding (both edges of A and B):
 * 11 pulses per motor turn x 4 edges x ~30:1 gearbox (330 rpm version).
 * Measured 2026-11-28: 5 hand turns = 7180 counts (docs/ms2/enc_left_5turns.txt), so the
 * gearbox is nearer 1:32.6 than 1:30. Single turns read 1398 and 1403. */
#define ENCODER_COUNTS_PER_REV 1436.0f

#define MOTOR_MAX_SPEED_MPS 1.12f /* no-load wheel speed at full duty (330 rpm x pi x 65 mm) */

/* ---- TUNING: complementary filter -------------------------------------------- */

/* angle = a * (angle + gyro*dt) + (1 - a) * accel_angle. 0.995 at 200 Hz is a ~1 s time
 * constant: lower values let the robot's own acceleration fool the tilt estimate. */
#define FILTER_ALPHA 0.995f
#define GYRO_CALIB_SAMPLES 500      /* ~2.5 s at 200 Hz; robot must be still */
#define GYRO_CALIB_MAX_SPREAD_DPS 3.0f /* larger spread means it moved: calibrate again */

/*
 * Gains below were picked with a sweep against the simulated robot: the middle
 * of the range that keeps a nominal, a heavier/taller, a weaker-motor and a
 * sloppier-gearbox robot all balancing, driving, turning, following a changing
 * speed command and surviving a push.
 * Treat them as a starting point for the real robot, not the answer.
 */

/* ---- TUNING: inner (balance) loop: tilt -> motor command --------------------- */

/* Tuned on the assembled robot 2026-12-01 with `balance_demo 0 hold` (logs: bal_try*.log
 * on the board). Sim values 0.30 / 0.005 / 20 balanced but buzzed with growing bursts;
 * angle 0.20 / 0.003 with speed 10 / 3 holds within about +-0.1 deg (sd), wheels still
 * ~40% of the time, a small rock or buzz from gearbox backlash and the deadband. Speed
 * KI 2 was calmer but drifted 0.67 m in test_balance_sim (limit 0.5); KI 4 rocked more. */
#define ANGLE_KP 0.20f    /* motor command per degree of tilt error (full duty at ~5 deg) */
#define ANGLE_KI 0.000f   /* small or zero */
#define ANGLE_KD 0.003f   /* motor command per deg/s of tilt rate (from the gyro) */
#define ANGLE_I_LIMIT 0.2f

/* ---- TUNING: outer (speed) loop: speed error -> target tilt ------------------- */

#define SPEED_KP 10.0f       /* degrees of lean per m/s of speed error */
#define SPEED_KI 3.0f        /* also absorbs the robot's balance-point offset */
#define SPEED_I_LIMIT 6.0f   /* deg */
#define MAX_TARGET_TILT_DEG 8.0f
#define SPEED_FILTER_ALPHA 0.3f /* low-pass on measured speed (0..1, higher = less smoothing) */

#define MAX_SPEED_MPS 0.6f   /* commands above this are clipped */
#define MAX_ACCEL_MPS2 0.8f  /* commanded speed ramps at most this fast */

/* ---- TUNING: steering --------------------------------------------------------- */

#define TURN_KP 0.005f        /* motor command per deg/s of turn-rate error */
#define MAX_TURN_RATE_DPS 120.0f
#define MAX_TURN_CMD 0.3f     /* keep most of the motor range for balancing */

/* ---- TUNING: safety ----------------------------------------------------------- */

/* 15 since 2026-12-01: the robot now has a foot that catches a forward tip at ~18 deg
 * (resting tilt 17.9). At 45 it kept driving flat out while lying on the foot. */
#define FALL_ANGLE_DEG 15.0f     /* beyond this: fallen, motors off */
#define START_ANGLE_DEG 8.0f     /* only start balancing from closer to upright than this */
#define RECOVER_TIME_S 0.5f      /* held upright this long after a fall -> balance again */
#define CMD_TIMEOUT_S 0.25f      /* no command from Behaviour for this long -> motors off */
#define IMU_MAX_ERRORS 10        /* consecutive failed IMU reads -> motors off */

/* ---- TUNING: drive-only mode -------------------------------------------------- */

/*
 * Drive-only mode is for running the robot on stabilizer wheels before balancing
 * works (ROBOT_DRIVE_ONLY=1, or `balance_demo ... drive`). The tilt loop is off:
 * each wheel gets its own speed loop, a feedforward from MOTOR_MAX_SPEED_MPS plus
 * PI on that wheel's measured speed. The IMU is optional in this mode; without it
 * the tilt reads 0. Speed, acceleration and turn limits are the ones above.
 */
#define DRIVE_KP 1.0f            /* motor command per m/s of wheel speed error */
#define DRIVE_KI 3.0f            /* motor command per (m/s x s) */
#define DRIVE_I_LIMIT 0.3f       /* motor command */
#define DRIVE_TIP_ANGLE_DEG 45.0f /* tipped over off its stabilizers: motors off */

#endif /* BALANCE_BALANCE_CONFIG_H */
