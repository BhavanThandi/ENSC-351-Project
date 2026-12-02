# Integration test checklist

For the team meeting where every piece runs together on the real hardware. Work top to
bottom: each step only needs the ones above it. Tick the boxes, write down anything odd.

What is already verified **without** hardware (VM, host build): all 28 automated tests,
including under AddressSanitizer; the whole `robot` running with the simulated robot and a
synthetic camera recording (Follow drove at 0.40 m/s toward the tag, video and boxes
reached the page, Stop worked); the systemd watchdog restarting a frozen `robot`; all
non-web code compiling for the board. What is left is the hardware.

## 0. Board setup (once, needs internet on the board, e.g. a phone hotspot)

- [ ] `sudo apt install libwebsockets-dev libjson-c-dev` on the board. Without these the full
      program can't run there (the board currently has neither).
- [ ] On the VM, recopy the sysroot from the board ([building.md](building.md), "Making the sysroot"), then
      cross-build: `cmake -S . -B build-bby -DCMAKE_TOOLCHAIN_FILE=cmake/aarch64-toolchain.cmake && cmake --build build-bby`.
      Check `readelf -d build-bby/robot | grep NEEDED` lists `libwebsockets.so.19`.
      (Or build natively on the board: `cmake -S . -B build && cmake --build build -j4`. On the
      board this now picks the real hardware; check the configure output says
      `Balance hardware backend: linux`.)
- [ ] Package and copy: `cmake --install build-bby --prefix ~/robot-pkg && scp -r ~/robot-pkg <user>@192.168.7.2:~/`.
      Run the steps below from `~/robot-pkg` on the board.

## 1. Controller (Albert's module; anyone can run it)

- [x] Pair the Xbox controller (`src/behaviour/README.md`, "Pairing"). USB cable also works.
      2026-12-01: the board's built-in Bluetooth (CC33xx) does not work on this image
      (`hciconfig hci0 up` -> Input/output error), so pads pair through a USB Bluetooth
      dongle (ASUS USB-BT600, Realtek, works out of the box). Two Xbox Series pads
      (firmware 5.09, Bluetooth LE) connected but kept flashing and sent no input; a
      firmware update (Xbox Accessories app) may fix that. A **PS5 DualSense** works:
      Circle = kill, Options = re-arm.
- [x] `sudo ./controller_demo` shows `connected` and the pad's name. The start-up line should
      say the X/Y swap is on for an Xbox pad.
- [x] Left stick forward reads `L(+0.00, +1.00)`, right reads `+1.00` on x.
- [x] Press each button: A = `SOUTH`, **B = `EAST` (the kill button)**, X = `WEST`, Y = `NORTH`,
      Menu = `START` (re-arm), LB/RB = `L1`/`R1`, triggers past half = `L2`/`R2`.
      If X/Y are the wrong way round: `CONTROLLER_SWAP_NORTH_WEST=0` (or `1`).
- [x] Turn the controller off: `connected` goes false within a second or two.

## 2. Camera and Vision (Ishaan)

- [x] Once per board: `sudo bash deploy/vision_check.sh overlay` and reboot (the 7.2 kernel
      ships no BeagleY-AI camera overlay). Then `sudo bash deploy/vision_check.sh test`
      walks through this whole step. By hand instead:
- [x] `sudo sh deploy/camera_setup.sh`, then `./vision_demo 30` with the printed tag at a
      tape-measured 2.0 m: distance reads about 2.0 m. Move it left: `offset_x` negative.
      2026-11-29: 1.97 m (with FOCAL_PX 1520), offset_x -0.03 centred. The camera was held
      upside down for this, so left read +0.32 and the tag read low (offset_y -0.75), as
      expected for a 180-degree camera; it gets mounted the right way up. Board builds must
      be Release (the CMake default on the board now): Debug runs Vision at ~3 frames/s.
- [x] Re-check `FOCAL_PX` now that distance uses the tag's side length:
      record a still clip at 2.0 m and run `./marker_check clip.raw 2.0 4` (src/vision/README.md).
      2026-11-29: 1553 px from 137 detections (was 1520), changed in frame_source.h.
- [x] Each person gets a **different tag ID**, printed with at least 1.6 cm extra white margin.
      (Tags 0 and 1.)
- [x] Detection while walking at a normal pace, at 1, 2 and 3 m.
      2026-12-01, two people with tags 0 and 1 walking at once, 10 s per round, every tag
      counted with `marker_check` (vision_demo only shows the followed one). Measured
      distances were ~2.1, ~2.9 and ~3.2 m (people stood further back than the round names):
      tag 0 seen in 92/95/94 % of frames, tag 1 in 56/36/100 %. Tag 1 always had a high
      margin when found (40-58, minimum 20), so its misses were the tag turned away or
      blocked by the other walker, not detection. 56-60 ms a frame with two tags. Nobody
      was actually at 1 m.

## 3. Voice (Noah)

- [x] `arecord -l` to find the USB mic, then `ROBOT_VOICE_DEVICE=plughw:<card>,<dev> ./voice_demo`
      recognises "stop", "stay" and "follow me" (or `./voice_demo plughw:<card>,<dev>`).
      Done 2026-11-29 with `plughw:CARD=Device,DEV=0` (use the card name; the number moves).
      Works with the mic close to the mouth, including with the motors running and in the
      full robot / systemd service. At ~1 m "stop" is not heard, so the mic must be worn.
      2026-12-01, worn wireless mic (USB receiver, same card name) at 2-3 m: stop 10/10,
      stay 10/10, follow me 10/10 after its threshold went to 1e-15, no false follow me.
      Results: `docs/ms2/voice_bench.txt`.

## 4. Balance hardware (Bhavan; battery connected, wheels off the ground)

- [x] `sudo ./balance_hwcheck motor left 0.2` / `right 0.2`: each wheel rolls **forward**,
      and its encoder change has the same sign. Otherwise flip `MOTOR_*_SIGN` / `ENCODER_*_SIGN`.
      **Re-check after every re-wiring.** After final assembly (2026-11-30) the motors came
      out crossed and reversed and the robot's drive-only loop ran the wheels flat out at
      power-on; fixed in `balance_config.h` (left = pwmchip 3, right = 4, both signs -1).
- [x] Turn each wheel exactly once by hand with `sudo ./balance_hwcheck enc`: set
      `ENCODER_COUNTS_PER_REV` (currently 1436).
- [x] Find the smallest duty that turns each wheel: set `MOTOR_DEADBAND`.
- [x] `sudo ./balance_hwcheck imu`: lean forward, tilt and rate go positive; read the tilt
      when balanced by hand: `IMU_TILT_OFFSET_DEG`. 2026-11-30, assembled: -1.4 deg.
- [x] `sudo ./balance_hwcheck off` leaves every motor output at 0.
- [x] Rebuild after changing `balance_config.h`.
- Camera tilt servo: **dropped** (2026-12-01). The camera is fixed in place, aimed at chest
  height. (On 2026-11-30 the signal was right, 50 Hz and 2.0 ms at +45 on pin 12, but two
  servos failed and the 5 V servo supply looked dead.) The code still sends the servo
  signal on pin 12; with nothing connected it does nothing.

## 5. Drive-only on stabilizers (the demo fallback)

- [ ] `sudo ./balance_demo 0 drive` (wheels off the ground first): `wheels=` follows `fwd=`,
      turning makes one wheel faster, standing still makes no noise. Then on the floor.
      2026-11-30: `balance_demo 10 hold drive` with the wheels up stays completely still and
      doesn't fight a hand-spun wheel. The robot has no stabilizer wheels yet, so the floor
      part (and this demo fallback) needs a caster or skid on the case first.

## 6. The whole robot, started by hand

- [x] `sudo ROBOT_DRIVE_ONLY=1 ./robot` (on stabilizers) from `~/robot-pkg`. The log shows
      every module starting and `robot running`.
- [x] Laptop browser: `http://192.168.7.2:8080` shows the live camera picture with a box on
      the tag. Unlock with the token printed in the log (or `ROBOT_WEB_TOKEN`).
      (2026-11-30 over the phone hotspot: `http://<board's Wi-Fi address>:8080`.)
- [x] Press **Follow** with someone wearing the tag at about 3 m: the robot drives toward
      them and turns to keep them centred, stopping at the set distance (1.5 m).
      2026-12-01 on the floor, balancing: follows (+0.04..+0.14 m/s approaching, -0.05 when
      too close), searches and re-finds the tag. Behaviour asked for camera +28..+30 deg the
      whole time: the fixed camera needs to point about 20-30 deg higher.
      2026-11-30 with the wheels in the air (no stabilizers): works. Forward up to +0.27 m/s
      when far, backs off at -0.20 m/s when too close, 0 at the set distance, turns toward
      the person. It flips FOLLOW/SEARCH often because the fixed camera (servo broken)
      aims low and the tag leaves the top of the picture: aim the camera higher.
      Note: without the service, run `deploy/camera_setup.sh` after each boot first.
- [x] Walk out of view: it turns toward where you went for 4 s, then waits; walk back in
      and it follows again. (2026-11-30, wheels in the air.)
- [x] Two people with different tags: click the other one on the page; the robot switches.
      (2026-11-30, wheels in the air: switched 34 -> 33 -> 34 -> 35; clicks beside a box are
      dropped. Person IDs climb quickly because the tag keeps dropping out; see above.)
- [x] Push the controller stick while following: it drives from the controller; let go and
      it follows again after 1 s.
- [x] Say "stop": it stops (balances in place / stands still) even with the stick held;
      Menu (START) or "follow me" resumes.
- [x] Press **B**: motors off (log: `KILLED`). Menu re-arms.
      (These three 2026-12-01 with the DualSense and the worn wireless mic, wheels in the
      air. A fall, e.g. turning the robot over, latches `STOP: fallen`; Options, "follow
      me" or webpage Stop -> Follow clears it.)
- [x] Close the browser tab: the robot stops (log: `No controlling browser left`).
- [x] Ctrl+C: everything shuts down, motors off. (Both 2026-11-30, wheels in the air.)

## 7. Starting on its own (systemd)

- [x] `sudo sh deploy/install.sh` (from `~/robot-pkg`), then edit `/opt/robot/robot.env`
      (`ROBOT_DRIVE_ONLY`, `ROBOT_VOICE_DEVICE`) and `sudo systemctl restart robot`.
      **Reinstall after every config change**: `/opt/robot` keeps the old build otherwise.
- [x] Reboot the board: the robot comes up by itself (`sudo journalctl -u robot -f`).
      (2026-11-30, drive-only, wheels in the air.)
- [x] Freeze test: `sudo kill -STOP $(pidof robot)`: within about 10 s the log shows a
      watchdog timeout and a fresh start, and the motors were zeroed in between.
      (2026-11-30: watchdog kill after 3 s, `motor outputs off`, restarted 3 s later.)
- [ ] For development, `sudo systemctl disable --now robot` stops it starting at boot.

## 8. Balancing (when the chassis is built)

- [x] `sudo ./balance_demo 0 hold` with someone ready to catch it; tune per
      src/balance/README.md ("Tuning on the real robot"), gains on the command line.
      2026-12-01 (solo, with a leash; start it lying on its casing, raise it after the gyro
      calibration): direction check with speed_kp=0 first (wheels up), then 7 floor tries.
      Kept ANGLE_KP 0.20, ANGLE_KD 0.003, SPEED_KP 10, SPEED_KI 3 (balance_config.h):
      tilt sd ~0.1 deg, wheels still ~40% of the time, a small rock/buzz from backlash.
- [x] Then `ROBOT_DRIVE_ONLY=0` and repeat step 6 balancing.
      2026-12-01: balances, follows, stick driving (forward/back, turning +-45 deg/s), Circle
      kill and Options re-arm all work. After raising it from the floor it only balances in
      place (fall latch) until Options, "follow me" or webpage Stop -> Follow.
      Before that run the IMU's VCC wire had come loose (robot crash-looped with "no reply
      at 0x68"), and one earlier attempt ended with the whole board losing power, probably
      a flat battery: charge it before demos.
