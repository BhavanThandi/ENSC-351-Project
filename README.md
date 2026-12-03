# HUSS: Human-following Upright Self-balancing System

**HUSS** is a two-wheeled, self-balancing robot that follows a person around, built on a **BeagleY-AI** in C for **ENSC 351 (Embedded and Real-Time System Software)** at Simon Fraser University, Fall 2026.

It balances on two wheels with a 200 Hz cascaded PID loop, finds the person wearing a printed AprilTag in its camera, and follows them at a set distance. It also searches for them when they walk out of view. A webpage served by the robot shows the live video with detection boxes and lets you click a different person to follow. A PS5 controller and voice commands ("follow me", "stay", "stop") give manual and hands-free control. Everything runs on the board under Linux with a PREEMPT_RT kernel, as one multi-threaded C program started and supervised by systemd.

https://github.com/user-attachments/assets/50900f7f-2337-40e9-a5d2-b51ea3e167d7

## Features

- **Self-balancing** on two wheels: a complementary filter estimates tilt from an MPU6050-type IMU over I2C, and a cascaded speed → angle PID loop drives two DC motors through DRV8871 drivers with 20 kHz PWM.
- **Person following** with AprilTags (tag36h11) detected on the CPU at about 9 frames a second. Distance comes from the tag's size and the calibrated camera focal length. A lost target is searched for, then re-acquired by tag ID and colour-histogram re-identification.
- **Live webpage**: JPEG video with detection boxes over a WebSocket, Follow / Manual / Stop modes, follow distance, and click-to-switch target. Control is protected by a token.
- **Voice commands** with PocketSphinx keyword spotting on a worn wireless mic.
- **Bluetooth game controller** for manual driving, with a kill button that cuts the motors.
- **Real-time and fail-safe**: SCHED_FIFO threads, `mlockall`, absolute-time `clock_nanosleep` loops, a systemd software watchdog, motor outputs zeroed around every restart, and latched stops after a fall or a voice "stop".
- **Fully testable without hardware**: a physics simulation of the robot, a synthetic camera, and 28 automated tests.

## How it works

### Software architecture

The program (`src/app/main.c`) runs one thread per module. Modules never call each other: they exchange small structs through **mailboxes**, each holding the newest message behind a mutex, with a sequence number and timestamp. Each interface has a header in [`include/interfaces/`](include/interfaces/), documented in [docs/interfaces.md](docs/interfaces.md).

```mermaid
flowchart LR
    CAM[/"IMX219 camera"/] --> V["Vision<br/>~9 Hz"]
    V -->|"target offset, distance"| B["Behaviour<br/>50 Hz"]
    V -->|"boxes, video frames"| W["Web<br/>30 Hz"]
    W -->|"clicked person"| V
    V -->|"torso crops"| R["Re-ID"]
    R -->|"target found again"| V
    W -->|"mode, settings"| B
    VO["Voice"] -->|"follow me / stay / stop"| B
    C["Controller"] -->|"sticks, buttons"| B
    B -->|"speed, turn rate, enable"| BAL["Balance<br/>200 Hz"]
    BAL -->|"tilt, wheel speed, fallen"| B
    BAL <--> HW[/"IMU, encoders, motors"/]
    W <-->|"WebSocket"| BR[/"Browser"/]
```

| Module | Does | Code |
|---|---|---|
| **Balance** | Tilt estimate, cascaded PID control, motor and encoder drivers, fall detection | [`src/balance/`](src/balance/) |
| **Vision** | Camera capture (V4L2), Bayer → grey, AprilTag detection, ID tracking, target position and distance | [`src/vision/`](src/vision/) |
| **Behaviour** | Chooses the mode and turns targets, voice, controller and webpage input into speed and turn commands | [`src/behaviour/`](src/behaviour/) |
| **Web** | HTTP and WebSocket server (libwebsockets), JPEG video, click-to-switch matching, token authentication | [`src/web/`](src/web/) |
| **Re-ID** | Colour-histogram matching of torso crops to re-find a target that disappeared | [`src/reid/`](src/reid/) |
| **Voice** | ALSA capture → FFmpeg filter → PocketSphinx keyword spotting | [`src/voice/`](src/voice/) |

### Balancing

Every 5 ms the balance thread reads the IMU and the encoders, estimates the tilt, and sets the motor duty cycles.

```mermaid
flowchart LR
    SP["Speed command<br/>(from Behaviour)"] --> E1(("−"))
    E1 --> SPI["Speed PI<br/>50 Hz"]
    SPI -->|"target tilt"| E2(("−"))
    E2 --> APD["Angle PD<br/>200 Hz"]
    APD --> MIX["± turn,<br/>deadband"]
    MIX --> PWM["PWM → DRV8871<br/>→ motors"]
    ENC["Encoders"] --> WS["Wheel speed"] --> E1
    IMU["IMU"] --> CF["Complementary<br/>filter"] -->|"tilt"| E2
```

- **Tilt estimate:** a complementary filter, `angle = 0.995 × (angle + gyro·dt) + 0.005 × accel_angle`. The gyro is smooth but drifts; the accelerometer doesn't drift but is noisy and fooled by acceleration. The gyro bias is calibrated while the robot is held still at start-up.
- **Cascaded control:** the outer loop compares the measured wheel speed with Behaviour's speed command and outputs a **target lean angle**: to speed up, lean forward. The inner loop drives the motors to hold that angle. The robot moves by leaning, and balances in place when the command is zero.
- **Turning** adds to one wheel's command and subtracts from the other. A **deadband** offset lets small commands overcome gearbox friction.
- **Tuning:** gains were found on a simulated robot, swept across heavier, weaker and sloppier variants, then retuned on the real robot. The final gains hold the tilt within about ±0.1°.
- **Safety:** the motors turn off past 15° of tilt (a fall), after 250 ms without a command, or after 10 failed IMU reads. A fall latches a stop, so a robot that is stood back up balances in place instead of driving off.

More detail, including the tuning procedure: [src/balance/README.md](src/balance/README.md).

### What the robot does

| Situation | Robot |
|---|---|
| Starts, nobody connected | **STOP**: balances in place, wheels still |
| Webpage **Follow**, target visible | Turns to keep the target centred and drives to keep the set distance (default 1.5 m) |
| Webpage **Follow**, target lost | Turns toward where it was last seen for 4 s, then waits; follows again when it reappears |
| Controller stick moved (any mode) | Drives from the controller; back to the previous mode 1 s after letting go |
| Controller **Circle** (kill) | Motors off. **Options** re-arms |
| Voice "stop" / "stay" | STOP, even while someone holds the stick. Latched until "follow me", Options, or webpage Stop → Follow |
| Fall | Motors off; when stood back up it balances in place but doesn't drive off |
| Webpage closed or silent | STOP (the controller still drives) |

**STOP never turns the motors off**, so stopping never makes the robot fall over; only the kill button and a fall do. Every rule is listed in [`src/behaviour/behaviour_logic.h`](src/behaviour/behaviour_logic.h) and has a test in [`tests/test_behaviour_logic.c`](tests/test_behaviour_logic.c).

### Real-time and reliability

- **PREEMPT_RT kernel** with **SCHED_FIFO** priorities: encoder thread 85, balance loop 80. The other modules run as normal threads.
- **`mlockall`** keeps the program in RAM, so the control loop never waits on a page fault. Loops sleep with `clock_nanosleep(TIMER_ABSTIME)` so timing errors don't accumulate.
- **Watchdog:** main checks that Balance and Behaviour keep publishing, and only then sends systemd `WATCHDOG=1`. If either hangs, or the whole program freezes, systemd kills it after 3 s and restarts it. Because sysfs PWM keeps its last duty cycle when a process dies, the service zeroes the motor outputs before every start and after every stop. The systemd watchdog restarts only the program, in seconds, where the hardware watchdog would reboot the whole board.
- **Untethered:** the program runs from the SD card, starts at boot, and is reached over Wi-Fi.

## Hardware

BeagleY-AI, MPU6050-type IMU, two DC gear motors with Hall encoders, two DRV8871 drivers, a 3S LiPo, an IMX219 camera, a wireless USB microphone, and a PS5 controller over a USB Bluetooth dongle. The parts list, header pin table, device tree overlays and measured constants are in **[docs/hardware.md](docs/hardware.md)**.

![Wiring schematic](docs/images/wiring.svg)

| Interface | Used for |
|---|---|
| I2C | IMU (`/dev/i2c-1`) |
| PWM (ePWM, sysfs) | Two motor drivers at 20 kHz |
| GPIO (character device, edge events) | Quadrature decoding of both wheel encoders |
| CSI + V4L2 | Camera |
| USB + ALSA | Microphone |
| Bluetooth + evdev | Game controller |
| Wi-Fi | SSH and the webpage |

## Results

Measured on the finished robot (full log: [docs/integration_test.md](docs/integration_test.md)):

- Balances on its own with the tilt within about ±0.1° (standard deviation), and follows, drives and stops while balancing.
- AprilTag detection at 56-60 ms a frame on the board. Two people walking at 2-3 m: the followed tag was seen in 92-95 % of frames.
- Distance within 2 % at 2.0 m after focal-length calibration.
- Voice with the worn mic at 2-3 m: "stop", "stay" and "follow me" each recognised 10 out of 10 times, with no false "follow me" in normal conversation.
- Watchdog: a frozen program is killed after 3 s and restarted, with the motors zeroed in between.
- Starts by itself at power-on and is controlled over a phone hotspot.

## Getting started

Build and run everything on a Linux PC against the simulated robot:

```sh
sudo apt install cmake gcc pkg-config libwebsockets-dev libjson-c-dev
cmake -S . -B build-host
cmake --build build-host -j
(cd build-host && ctest --output-on-failure)
./build-host/balance_demo 10 hold        # balance controller on the simulated robot
```

Building for the board (natively or cross-compiled), deploying as a systemd service, configuration, webpage security and developing the webpage without the robot: **[docs/building.md](docs/building.md)**.

## Repository layout

```
src/app/main.c        creates the mailboxes, starts every module, runs the watchdog
src/balance/          balance control, filter, PID, hardware drivers, simulator
src/vision/           camera, AprilTag detection, tracking, geometry
src/behaviour/        mode logic and the game controller
src/web/              web server, video encoding, click matching; static/ is the webpage
src/reid/             colour-histogram re-identification
src/voice/            keyword spotting
src/common/           mailbox, threads, timing, systemd notify
include/interfaces/   one header per message passed between modules
fake/                 fake data for every interface (demos and tests)
tests/                unit, simulation and end-to-end tests
deploy/               systemd service, install script, camera setup and overlay
docs/                 hardware, building, interfaces, integration results, printable tags
third_party/          AprilTag detector, stb_image_write
prototypes/           early standalone tracker experiment
```

## Testing

`ctest` runs 28 tests on the host, including under AddressSanitizer: the mailbox, the complementary filter and controller, the balance controller on the simulated robot (holding, driving, turning, pushes, falls), every Behaviour rule, the vision pipeline end to end on synthetic camera clips, the web server and authentication, the JPEG encoder, click matching, Re-ID and the systemd notify protocol. `fake_demo` runs the real Behaviour against fake data for every other module.

## Limitations and future work

- **AprilTags instead of AI person detection.** The plan was to detect people with the AM67A's AI accelerator, but TI Edge AI wasn't available on the board's Debian image, so the target wears a printed tag. Everything after the detector would stay the same with a person detector.
- **Fixed camera.** The tilt servo was dropped, and the fixed camera aims a little low, so following works best at 2-3 m.
- **Colour-only Re-ID** can confuse people wearing similar clothes.
- **Plain HTTP:** the control token could be sniffed on a shared network, so the robot is used on a private hotspot.
- **Possible next steps:** read the encoders with the AM67A's eQEP hardware counters instead of a userspace thread, and move the balance loop to the R5F real-time core (`balance_control.c` has no OS dependencies).

## Team

| Area | Team member |
|---|---|
| Balance, motors, wiring and power; team lead and integration | Bhavan |
| Vision | Ishaan |
| Behaviour, safety, the Bluetooth controller, and the chassis | Albert |
| Web and streaming, click-to-switch | Joban |
| Re-identification and voice commands | Noah |

## Acknowledgements

- [AprilTag](https://github.com/AprilRobotics/apriltag) by the APRIL Robotics Laboratory, University of Michigan (BSD 2-Clause), vendored in [`third_party/apriltag`](third_party/apriltag/).
- [stb_image_write](https://github.com/nothings/stb) by Sean Barrett (public domain / MIT), vendored in [`third_party/stb`](third_party/stb/).
- [PocketSphinx](https://github.com/cmusphinx/pocketsphinx), [libwebsockets](https://libwebsockets.org/) and [json-c](https://github.com/json-c/json-c), used as system packages.

## License

[MIT](LICENSE). The vendored libraries in `third_party/` keep their own licenses.
