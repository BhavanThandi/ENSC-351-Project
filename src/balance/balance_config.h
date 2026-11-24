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
 *  10         GPIO15  EHRPWM0_A         MDD3A M1A  (left motor)
 *   8         GPIO14  EHRPWM0_B         MDD3A M1B  (left motor)
 *  31         GPIO6   EHRPWM1_A         MDD3A M2A  (right motor)
 *  33         GPIO13  EHRPWM1_B         MDD3A M2B  (right motor)
 *  12         GPIO18  ECAP2 APWM        SG90 signal (servo powered from its own 5V)
 *  16         GPIO23  input             left encoder A
 *  18         GPIO24  input             left encoder B
 *  37         GPIO26  input             right encoder A
 *  13         GPIO27  input             right encoder B
 *  23         GPIO11  SPI0 SCLK         MCP3208 CLK  (/dev/spidev0.0)
 *  19         GPIO10  SPI0 MOSI         MCP3208 DIN
 *  21         GPIO9   SPI0 MISO         MCP3208 DOUT
 *  24         GPIO8   SPI0 CE0          MCP3208 CS
 *   6, 9, ... GND                       MPU6050, MDD3A, encoder, servo and MCP3208 grounds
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

/* Tilt reading when the robot is truly balanced (IMU not mounted perfectly level). */
#define IMU_TILT_OFFSET_DEG 0.0f

/* ---- HARDWARE: motors (Cytron MDD3A, two PWM inputs per motor) --------------- */

/* sysfs PWM: /sys/class/pwm/pwmchip<chip>/pwm<channel>. Channel 0 = A, 1 = B.
 * The chip numbers depend on probe order. `ls -l /sys/class/pwm/` shows which
 * pwmchip is which: 23000000.pwm = ePWM0, 23010000.pwm = ePWM1, and the servo is
 * the remaining eCAP chip (a 231x0000 address, npwm = 1).
 * Read from the board 2026-11-16: pwmchip3 = 23000000 (ePWM0), pwmchip4 = 23010000
 * (ePWM1), pwmchip2 = 23120000 (eCAP2). */
#define MOTOR_PWM_FREQ_HZ 20000 /* MDD3A accepts up to 20 kHz; above hearing range */
#define MOTOR_LEFT_A_CHIP 3
#define MOTOR_LEFT_A_CHANNEL 0
#define MOTOR_LEFT_B_CHIP 3
#define MOTOR_LEFT_B_CHANNEL 1
#define MOTOR_RIGHT_A_CHIP 4
#define MOTOR_RIGHT_A_CHANNEL 0
#define MOTOR_RIGHT_B_CHIP 4
#define MOTOR_RIGHT_B_CHANNEL 1

/* Flip to -1 if a wheel spins backwards for a positive command. */
#define MOTOR_LEFT_SIGN 1.0f
#define MOTOR_RIGHT_SIGN -1.0f /* mirrored motor: usually the opposite of the left */

/* Duty below which the motor doesn't turn (gearbox friction). The controller adds
 * this so small commands still move the wheels. TODO(Bhavan): measure on the robot. */
#define MOTOR_DEADBAND 0.05f

/* ---- HARDWARE: wheel encoders (Hall A/B, GPIO character device) -------------- */

/* Left: GPIO23 (A, pin 16), GPIO24 (B, pin 18). Right: GPIO26 (A, pin 37), GPIO27 (B, pin 13).
 * From `gpioinfo GPIO23` (etc.; libgpiod v2 has no gpiofind) on the board 2026-11-16.
 * A and B of one wheel must be on the same chip. */
#define ENCODER_LEFT_CHIP "/dev/gpiochip1"
#define ENCODER_LEFT_A_LINE 7
#define ENCODER_LEFT_B_LINE 10
#define ENCODER_RIGHT_CHIP "/dev/gpiochip2"
#define ENCODER_RIGHT_A_LINE 36
#define ENCODER_RIGHT_B_LINE 33

/* Flip to -1 if a wheel counts down when it rolls forward. */
#define ENCODER_LEFT_SIGN 1.0f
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
 * TODO(Bhavan): verify: turn a wheel exactly once by hand and read the count. */
#define ENCODER_COUNTS_PER_REV 1320.0f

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

#define ANGLE_KP 0.30f    /* motor command per degree of tilt error (full duty at ~3 deg) */
#define ANGLE_KI 0.000f   /* small or zero */
#define ANGLE_KD 0.005f   /* motor command per deg/s of tilt rate (from the gyro) */
#define ANGLE_I_LIMIT 0.2f

/* ---- TUNING: outer (speed) loop: speed error -> target tilt ------------------- */

#define SPEED_KP 20.0f       /* degrees of lean per m/s of speed error */
#define SPEED_KI 2.0f        /* also absorbs the robot's balance-point offset */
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

#define FALL_ANGLE_DEG 45.0f     /* beyond this: fallen, motors off */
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
