# Hardware

The parts, how they are wired to the BeagleY-AI, and the constants measured on the finished robot. The authoritative pin map is the comment block and defines at the top of [`src/balance/balance_config.h`](../src/balance/balance_config.h).

## Parts

| Part | What it does | Connected to |
|---|---|---|
| **BeagleY-AI** (TI AM67A, 4x Cortex-A53) | Runs everything: Debian 13, kernel 7.2 PREEMPT_RT | |
| **MPU6050-compatible IMU** (the module fitted is an MPU6500 clone, `WHO_AM_I` 0x70) | Accelerometer and gyro for the tilt estimate | I2C1 |
| **2x DC gear motor with Hall quadrature encoder** (330 rpm no-load, 11 pulses per motor turn, ~1:32.6 gearbox) | Drive and balance; wheel speed and distance | Motor: DRV8871. Encoder: 2 GPIO inputs each |
| **2x 65 mm wheels** | | |
| **2x TI DRV8871 motor driver** (one per motor) | H-bridge, two PWM inputs (IN1, IN2) | ePWM0 / ePWM1 |
| **3S LiPo battery** | Motor power through the DRV8871s, and the board's supply | |
| **IMX219 camera** (Raspberry Pi Camera v2 sensor) | 1080p frames for AprilTag detection and the web video | CSI0 |
| **Wireless lavalier microphone with USB receiver** | Voice commands, worn by the user | USB (ALSA card `Device`) |
| **ASUS USB-BT600 Bluetooth dongle** | The board's built-in Bluetooth doesn't work on this image | USB |
| **Sony DualSense (PS5) controller** | Manual driving, kill and re-arm | Bluetooth (through the dongle) |
| **Printed AprilTags** (tag36h11, 12.7 cm black square) | Worn on the chest by the person to follow: [docs/tags/](tags/) | |
| Case with a front **foot** | Catches a forward tip at about 18°; Balance treats anything past 15° as a fall and turns the motors off | |

The camera tilt servo (SG90 on eCAP2) in the original design was dropped: the camera is mounted fixed at chest height. An MCP3208 ADC on SPI0 was reserved in the pin plan but is not used.

## Wiring

```mermaid
flowchart LR
    BAT["3S LiPo"]
    REG["5 V supply"]
    BBY["BeagleY-AI"]
    IMU["MPU6050 IMU"]
    DL["DRV8871<br/>left"]
    DR["DRV8871<br/>right"]
    ML(("Left<br/>motor"))
    MR(("Right<br/>motor"))
    EL["Left encoder"]
    ER["Right encoder"]
    CAM["IMX219 camera"]
    USB["USB: mic receiver,<br/>Bluetooth dongle"]

    BAT -->|VM| DL
    BAT -->|VM| DR
    BAT --> REG -->|5 V| BBY
    BBY -->|"I2C1 SDA/SCL (pins 3, 5)"| IMU
    BBY -->|"ePWM0 A/B (pins 10, 8)"| DL --> ML
    BBY -->|"ePWM1 A/B (pins 31, 33)"| DR --> MR
    EL -->|"GPIO26, GPIO27 (pins 37, 13)"| BBY
    ER -->|"GPIO23, GPIO24 (pins 16, 18)"| BBY
    CAM -->|CSI0| BBY
    USB --- BBY
```

All grounds are common: the board, both DRV8871s, the IMU, the encoders and the **battery negative**. The IMU and both encoders are powered from the board's **3.3 V** (pin 1), not 5 V, so their outputs are safe for the 3.3 V GPIOs.

### Header pins

| Header pin | Signal | Function | Wired to |
|---|---|---|---|
| 1 | 3.3 V | Power | IMU VCC, both encoder VCCs |
| 3 | GPIO2 | I2C1 SDA | IMU SDA |
| 5 | GPIO3 | I2C1 SCL | IMU SCL (address 0x68) |
| 10 | GPIO15 | EHRPWM0_A | Left DRV8871 IN1 |
| 8 | GPIO14 | EHRPWM0_B | Left DRV8871 IN2 |
| 31 | GPIO6 | EHRPWM1_A | Right DRV8871 IN1 |
| 33 | GPIO13 | EHRPWM1_B | Right DRV8871 IN2 |
| 37 | GPIO26 | Input | Left encoder A |
| 13 | GPIO27 | Input | Left encoder B |
| 16 | GPIO23 | Input | Right encoder A |
| 18 | GPIO24 | Input | Right encoder B |
| 6, 9, ... | GND | Ground | Everything above, and the battery negative |

Which way each motor turns for a positive command is set in software (`MOTOR_LEFT_SIGN`, `MOTOR_RIGHT_SIGN`, `ENCODER_*_SIGN`), so swapping a motor's leads only needs a sign flip, not re-soldering.

## How each interface is driven from Linux

| Hardware | Linux interface | Code |
|---|---|---|
| IMU | I2C character device `/dev/i2c-1`, read 200 times a second | [`src/balance/hw/mpu6050.c`](../src/balance/hw/mpu6050.c) |
| Motors | sysfs PWM, `/sys/class/pwm/pwmchip3` (ePWM0) and `pwmchip4` (ePWM1), 20 kHz | [`src/balance/hw/pwm.c`](../src/balance/hw/pwm.c) |
| Encoders | GPIO character device (`/dev/gpiochip1`, `/dev/gpiochip2`), v2 line-request ioctl with edge events on both edges, decoded by a 16-entry quadrature table in a SCHED_FIFO thread | [`src/balance/hw/encoder.c`](../src/balance/hw/encoder.c) |
| Camera | V4L2 (`/dev/video-imx219-cam0`), pipeline formats set with `media-ctl` | [`src/vision/frame_source.c`](../src/vision/frame_source.c), [`deploy/camera_setup.sh`](../deploy/camera_setup.sh) |
| Microphone | ALSA (`arecord`) piped through FFmpeg into PocketSphinx | [`src/voice/voice.c`](../src/voice/voice.c) |
| Controller | evdev (`/dev/input/event*`) | [`src/behaviour/controller.c`](../src/behaviour/controller.c) |

### Device tree overlays

The PWM pins are switched to their PWM function with overlays, added to the `fdtoverlays` line in `/boot/firmware/extlinux/extlinux.conf` (then reboot):

```
fdtoverlays /overlays/k3-am67a-beagley-ai-pwm-epwm0-gpio15-gpio14.dtbo /overlays/k3-am67a-beagley-ai-pwm-epwm1-gpio6-gpio13.dtbo
```

The board's 7.2 kernel ships no overlay for the camera, so [`deploy/camera/`](../deploy/camera/) has the BeagleY-AI CSI0 IMX219 overlay, patched with the one pinctrl node the 7.2 base tree lacks. `sudo bash deploy/vision_check.sh overlay` compiles and installs it.

### Motor driver: drive/brake PWM

Each DRV8871 is driven in **slow decay** (drive/brake): for a forward command `c`, IN1 is held high and IN2 is PWM'd at `1 - c`, so the off part of every period brakes the motor instead of letting it coast. With drive/coast PWM at 20 kHz the motor current collapsed in every gap and the wheels didn't turn even at 40 % duty; with drive/brake the speed follows the duty cycle. Motors off (kill, fall, program stop) sets both inputs low, which lets the wheels coast.

## Measured constants

Measured on the assembled robot. Logs are in [`docs/ms2/`](ms2/).

| Constant | Value | How |
|---|---|---|
| Encoder counts per wheel turn | 1436 | 5 hand turns = 7180 counts (full quadrature) |
| Motor deadband | 4 % duty | Duty sweep, wheels in the air, 1 s per step |
| IMU tilt offset | -3.4° | Steady tilt while balancing after the foot was fitted |
| Camera focal length | 1553 px | `marker_check` on a tag at a tape-measured 2.0 m |
| Balance gains | angle P 0.20, D 0.003; speed P 10, I 3 | Tuned on the floor (7 tries); tilt holds within about ±0.1° |
| Tag detection | 56-60 ms a frame, two tags | Release build on the board |

## Bring-up

`balance_hwcheck` checks one piece at a time (run it from the install folder, with the wheels off the ground):

```sh
sudo ./balance_hwcheck imu              # lean forward: tilt and rate go positive
sudo ./balance_hwcheck enc              # turn each wheel by hand; counts go up rolling forward
sudo ./balance_hwcheck motor left 0.2   # wheel rolls forward and its count goes up (same for right)
sudo ./balance_hwcheck off              # every motor output to 0
```

Re-check the motor and encoder directions after **every** re-wiring: after final assembly the motors came out crossed and reversed, and the drive-only speed loop ran the wheels flat out at power-on. The full procedure, and how the balance gains were tuned, is in [src/balance/README.md](../src/balance/README.md). The step-by-step integration checklist with every result is [integration_test.md](integration_test.md).
