/*
 * mpu6050.h - MPU6050 IMU over Linux I2C (/dev/i2c-N).
 *
 * Configured for balancing: gyro +-500 deg/s, accel +-4 g, digital low-pass
 * filter at ~44 Hz (cuts motor vibration, adds ~5 ms delay), 1 kHz sampling.
 */
#ifndef BALANCE_HW_MPU6050_H
#define BALANCE_HW_MPU6050_H

#include <stdint.h>

typedef struct {
    int fd;
} mpu6050_t;

/* Open the bus, wake the chip and configure it. Returns 0 on success, -1 on failure. */
int mpu6050_open(mpu6050_t *imu, const char *i2c_device, uint8_t addr);

/* Read accel (g) and gyro (deg/s) in one burst. Returns 0 on success, -1 on failure. */
int mpu6050_read(mpu6050_t *imu, float accel_g[3], float gyro_dps[3]);

void mpu6050_close(mpu6050_t *imu);

#endif /* BALANCE_HW_MPU6050_H */
