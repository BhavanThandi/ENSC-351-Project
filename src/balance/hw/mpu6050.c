#include "balance/hw/mpu6050.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/i2c-dev.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "common/time_util.h"

/* Registers (MPU-6000/6050 register map) */
#define REG_SMPLRT_DIV 0x19
#define REG_CONFIG 0x1A
#define REG_GYRO_CONFIG 0x1B
#define REG_ACCEL_CONFIG 0x1C
#define REG_ACCEL_XOUT_H 0x3B /* 14 bytes: accel xyz, temperature, gyro xyz, big-endian */
#define REG_PWR_MGMT_1 0x6B
#define REG_WHO_AM_I 0x75

#define DLPF_44HZ 0x03
#define GYRO_FS_500 0x08   /* +-500 deg/s */
#define ACCEL_FS_4G 0x08   /* +-4 g */
#define CLOCK_PLL_XGYRO 0x01
#define GYRO_LSB_PER_DPS 65.5f
#define ACCEL_LSB_PER_G 8192.0f

static int write_reg(int fd, uint8_t reg, uint8_t value)
{
    uint8_t buf[2] = { reg, value };
    return write(fd, buf, 2) == 2 ? 0 : -1;
}

static int read_regs(int fd, uint8_t reg, uint8_t *buf, size_t len)
{
    if (write(fd, &reg, 1) != 1) {
        return -1;
    }
    return read(fd, buf, len) == (ssize_t)len ? 0 : -1;
}

int mpu6050_open(mpu6050_t *imu, const char *i2c_device, uint8_t addr)
{
    imu->fd = open(i2c_device, O_RDWR);
    if (imu->fd < 0) {
        fprintf(stderr, "[mpu6050] can't open %s: %s\n", i2c_device, strerror(errno));
        return -1;
    }
    if (ioctl(imu->fd, I2C_SLAVE, addr) < 0) {
        fprintf(stderr, "[mpu6050] can't select address 0x%02x: %s\n", addr, strerror(errno));
        goto fail;
    }

    uint8_t who = 0;
    if (read_regs(imu->fd, REG_WHO_AM_I, &who, 1) != 0) {
        fprintf(stderr, "[mpu6050] no reply at 0x%02x on %s (wiring? address?)\n", addr, i2c_device);
        goto fail;
    }
    if (who != 0x68) {
        /* clones often answer 0x70/0x72/0x98 and still work */
        fprintf(stderr, "[mpu6050] WHO_AM_I = 0x%02x (expected 0x68); continuing\n", who);
    }

    if (write_reg(imu->fd, REG_PWR_MGMT_1, 0x80) != 0) { /* reset */
        goto fail;
    }
    time_sleep_ms(100);
    if (write_reg(imu->fd, REG_PWR_MGMT_1, CLOCK_PLL_XGYRO) != 0 || /* wake, stable clock */
        write_reg(imu->fd, REG_CONFIG, DLPF_44HZ) != 0 ||
        write_reg(imu->fd, REG_SMPLRT_DIV, 0) != 0 ||                 /* 1 kHz with DLPF on */
        write_reg(imu->fd, REG_GYRO_CONFIG, GYRO_FS_500) != 0 ||
        write_reg(imu->fd, REG_ACCEL_CONFIG, ACCEL_FS_4G) != 0) {
        fprintf(stderr, "[mpu6050] configuration write failed\n");
        goto fail;
    }
    time_sleep_ms(50);
    return 0;

fail:
    close(imu->fd);
    imu->fd = -1;
    return -1;
}

int mpu6050_read(mpu6050_t *imu, float accel_g[3], float gyro_dps[3])
{
    uint8_t b[14];
    if (imu->fd < 0 || read_regs(imu->fd, REG_ACCEL_XOUT_H, b, sizeof(b)) != 0) {
        return -1;
    }
    for (int i = 0; i < 3; i++) {
        int16_t a = (int16_t)((b[2 * i] << 8) | b[2 * i + 1]);
        int16_t g = (int16_t)((b[8 + 2 * i] << 8) | b[8 + 2 * i + 1]);
        accel_g[i] = (float)a / ACCEL_LSB_PER_G;
        gyro_dps[i] = (float)g / GYRO_LSB_PER_DPS;
    }
    return 0;
}

void mpu6050_close(mpu6050_t *imu)
{
    if (imu->fd >= 0) {
        close(imu->fd);
        imu->fd = -1;
    }
}
