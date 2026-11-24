# Balance and Motors (owner: Bhavan)

Keeps the robot upright, drives at the speed and turn rate Behaviour asks for, and holds the camera steady. Runs as a 200 Hz `SCHED_FIFO` real-time thread.

## Files

| File | What it does |
|---|---|
| `balance.c` | The real-time loop: calibrate, then every 5 ms read sensors → control → motors, publish status |
| `balance_control.c` | All the control logic (no hardware): filter, cascaded PID, steering, safety states |
| `comp_filter.c` | Complementary filter and gyro bias calibration |
| `pid.c` | PID with integral and output limits |
| `wheel_speed.c` | Wheel speed from encoder counts (50 ms window) |
| `balance_config.h` | **Every pin, measurement and gain.** The only file you should need to edit to bring the robot up |
| `hw/balance_hw.h` | The hardware interface the loop talks to |
| `hw/balance_hw_linux.c` | Real hardware: `mpu6050.c` (I2C), `pwm.c` (sysfs PWM), `encoder.c` (GPIO character device) |
| `hw/balance_hw_sim.c` | Simulated hardware, used by the host build |
| `sim/robot_sim.c` | Physics model of the robot (wheeled inverted pendulum + DC motors + IMU/encoders) |
| `tools/balance_hwcheck.c` | Bench tool for checking each piece of hardware |
| `tools/balance_demo.c` | The real Balance module with stand-in Behaviour commands (`hold` = balance in place) |

Tests: `tests/test_balance_control.c` (unit tests) and `tests/test_balance_sim.c` (closed loop against the simulated robot). `ctest` also runs `balance_demo` on the simulated robot.

## How it works

**Tilt estimate.** The gyro is smooth but drifts; the accelerometer doesn't drift but is noisy and gets fooled when the robot accelerates. The complementary filter blends them:
`angle = 0.995 × (angle + gyro_rate × dt) + 0.005 × accel_angle`.
The gyro bias is measured at startup by averaging 500 readings while the robot is held still (it retries if the robot moved).

**Cascaded control.**
- *Outer loop, 50 Hz:* compare measured wheel speed with the commanded speed (ramped to limit acceleration). Too slow → lean forward; too fast → lean back. Output: a target tilt, at most ±8°. Its integral also finds the robot's true balance point.
- *Inner loop, 200 Hz:* tilt error × Kp + tilt rate (straight from the gyro) × Kd → motor command. Leaning forward of target drives the wheels forward, back under the body.
- *Steering:* the wheel-speed difference a turn needs (feedforward) plus a correction from the measured turn rate, added to one wheel and subtracted from the other.
- *Deadband compensation:* small commands are bumped up past the gearbox friction.

**Camera.** Leaning forward by θ points the camera down by θ, so the servo goes to `camera_pitch + θ` to hold the pitch Behaviour asked for relative to the ground.

**Safety states.**
- `DISABLED`: motors off. Entered when `enable` is false, Behaviour's command is older than 250 ms, or the robot is more than 8° from upright when enabled.
- `BALANCING`: motors on.
- `FALLEN`: past 45°, motors off. Reported to Behaviour as `fallen`. It balances again once someone stands it up and holds it within 8° for 0.5 s.
- 10 failed IMU reads in a row → motors off.

## Bring-up checklist (when the parts arrive)

Do these **in order**, with the **wheels off the ground** until step 6. Run everything as root (`sudo`).

1. **Pins.** Fill in the `HARDWARE` section of `balance_config.h`: the I2C bus (`ls /dev/i2c-*`, then `sudo i2cdetect -y -r <n>` should show `68`), the PWM chips/channels (set by the device-tree overlay), and the encoder GPIO lines (`gpioinfo`).
2. **IMU.** `sudo ./balance_hwcheck imu`. Lean the robot forward: `tilt` and `rate` must go **positive**. If not, fix `IMU_GYRO_AXIS/SIGN` and `IMU_ACCEL_*`. Hold it at its balance point and set `IMU_TILT_OFFSET_DEG` to the reading.
3. **Encoders.** `sudo ./balance_hwcheck enc`. Roll forward by hand: both counts must go **up** (else flip `ENCODER_*_SIGN`). Turn one wheel exactly once: the count change is `ENCODER_COUNTS_PER_REV`.
4. **Motors.** `sudo ./balance_hwcheck motor left 0.2`, then `right`. Each wheel must roll **forward** (else flip `MOTOR_*_SIGN`), and its encoder must count up. Find the smallest duty that turns each wheel: that's `MOTOR_DEADBAND`.
5. **Servo.** `sudo ./balance_hwcheck servo 20`: the camera should tilt **up** (else flip `SERVO_SIGN`). Adjust `SERVO_CENTER_US` until `servo 0` is level.
6. **Balance.** Hold the robot still and upright and run `sudo ./balance_demo 0 hold` (balance in place until Ctrl+C). Let go once calibration finishes. Keep a hand near it the first few times. `sudo ./balance_demo` (without `hold`) then drives it gently forward/back and turns. The full `robot` program won't balance until Behaviour sends `enable = true`.

## Tuning on the real robot

The gains in `balance_config.h` came from a sweep against the simulated robot, choosing values that also worked on heavier, weaker and sloppier variants. They're a starting point. If it misbehaves:

1. Set `SPEED_KP` and `SPEED_KI` to 0 (inner loop only; it will drift, that's fine).
2. Raise `ANGLE_KP` until it catches itself but oscillates quickly, then back off ~30%.
3. Raise `ANGLE_KD` to damp the oscillation. Too much makes it buzz (gyro noise).
4. Bring `SPEED_KP` back up until it stops drifting away; add `SPEED_KI` to hold position.
5. Fast small shaking usually means too much `ANGLE_KD` or gear backlash; slow big swaying means too much `SPEED_KP`.

You don't need to rebuild for each change: pass gains on the `balance_demo` command line, and it prints the gains it's using at startup. For step 1:

```sh
sudo ./balance_demo 0 hold speed_kp=0 speed_ki=0 angle_kp=0.3
```

The names are `angle_kp angle_ki angle_kd speed_kp speed_ki turn_kp alpha`. When it balances well, copy the values into `balance_config.h`.

Each `balance_hwcheck` check opens only the hardware it needs, so you can check the IMU before the PWM and encoder pins in `balance_config.h` are right.

Change one gain at a time. On exit the loop prints `ticks, overruns, IMU errors, longest tick`: overruns should be near zero when running as root.

## Running

```sh
# host: Balance on the simulated robot with fake Behaviour commands (or `hold`)
./build-host/balance_demo
./build-host/balance_demo 0 hold

# board
sudo ./balance_hwcheck imu
sudo ./balance_demo 0 hold
sudo ./robot
```

Pick the hardware with `-DBALANCE_HW=linux|sim` when configuring CMake (cross build defaults to `linux`, host to `sim`).

## Drive-only mode (stabilizer wheels)

`ROBOT_DRIVE_ONLY=1` (or `balance_demo ... drive`) switches balancing off: each wheel runs its own speed loop (feedforward from `MOTOR_MAX_SPEED_MPS` plus PI on its measured speed, gains `DRIVE_KP`/`DRIVE_KI` in `balance_config.h`), with the usual speed, acceleration and turn limits. Use it with stabilizer wheels so the rest of the team can test following and the controller on the real robot before balancing is tuned, and as the demo fallback.

- Needs only the motors and encoders; a missing IMU or servo is reported and the robot drives anyway (tilt reads 0).
- Tipping past `DRIVE_TIP_ANGLE_DEG` (45) turns the motors off.
- Standing still with zero command, the wheels are left unpowered (no humming).
- On the host the simulated robot gets stabilizers at ±8°: `./build-host/balance_demo 10 drive`. `test_balance_sim` checks speed holding, turning, stopping and tipping over.
- Tune on the robot: with the wheels off the ground, `sudo ./balance_demo 0 drive` and watch `wheels=` follow `fwd=`. If it overshoots or hunts, lower `DRIVE_KP` and `DRIVE_KI` in `balance_config.h` and rebuild.

## Known limits / next steps

- `TODO(Bhavan)`s in `balance_config.h`: real pin numbers, deadband, encoder counts.
- The encoders are decoded in a userspace thread (~7,000 edges/s per wheel at full speed). If counts go missing, use the AM67A's eQEP hardware counters instead.
- Moving the loop to the R5F core (stretch goal): `balance_control.c` has no OS dependencies, so it can be compiled for the R5F as is; `balance.c` would become an RPMsg bridge forwarding `behaviour_to_balance_t` / `balance_to_behaviour_t`.
