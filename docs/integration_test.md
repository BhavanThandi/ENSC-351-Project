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
- [ ] On the VM, recopy the sysroot from the board (README, "Making the board sysroot"), then
      cross-build: `cmake -S . -B build-bby -DCMAKE_TOOLCHAIN_FILE=cmake/aarch64-toolchain.cmake && cmake --build build-bby`.
      Check `readelf -d build-bby/robot | grep NEEDED` lists `libwebsockets.so.19`.
      (Or build natively on the board: `cmake -S . -B build && cmake --build build -j4`. On the
      board this now picks the real hardware; check the configure output says
      `Balance hardware backend: linux`.)
- [ ] Package and copy: `cmake --install build-bby --prefix ~/robot-pkg && scp -r ~/robot-pkg <user>@192.168.7.2:~/`.
      Run the steps below from `~/robot-pkg` on the board.

## 1. Controller (Albert's module; anyone can run it)

- [ ] Pair the Xbox controller (`src/behaviour/README.md`, "Pairing"). USB cable also works.
- [ ] `sudo ./controller_demo` shows `connected` and the pad's name. The start-up line should
      say the X/Y swap is on for an Xbox pad.
- [ ] Left stick forward reads `L(+0.00, +1.00)`, right reads `+1.00` on x.
- [ ] Press each button: A = `SOUTH`, **B = `EAST` (the kill button)**, X = `WEST`, Y = `NORTH`,
      Menu = `START` (re-arm), LB/RB = `L1`/`R1`, triggers past half = `L2`/`R2`.
      If X/Y are the wrong way round: `CONTROLLER_SWAP_NORTH_WEST=0` (or `1`).
- [ ] Turn the controller off: `connected` goes false within a second or two.

## 2. Camera and Vision (Ishaan)

- [ ] Once per board: `sudo bash deploy/vision_check.sh overlay` and reboot (the 7.2 kernel
      ships no BeagleY-AI camera overlay). Then `sudo bash deploy/vision_check.sh test`
      walks through this whole step. By hand instead:
- [ ] `sudo sh deploy/camera_setup.sh`, then `./vision_demo 30` with the printed tag at a
      tape-measured 2.0 m: distance reads about 2.0 m. Move it left: `offset_x` negative.
- [ ] Re-check `FOCAL_PX` now that distance uses the tag's side length:
      record a still clip at 2.0 m and run `./marker_check clip.raw 2.0 4` (src/vision/README.md).
- [ ] Each person gets a **different tag ID**, printed with at least 1.6 cm extra white margin.
- [ ] Detection while walking at a normal pace, at 1, 2 and 3 m.

## 3. Voice (Noah)

- [ ] `arecord -l` to find the USB mic, then `ROBOT_VOICE_DEVICE=plughw:<card>,<dev> ./voice_demo`
      recognises "stop", "stay" and "follow me" (or `./voice_demo plughw:<card>,<dev>`).

## 4. Balance hardware (Bhavan; battery connected, wheels off the ground)

- [ ] `sudo ./balance_hwcheck motor left 0.2` / `right 0.2`: each wheel rolls **forward**,
      and its encoder change has the same sign. Otherwise flip `MOTOR_*_SIGN` / `ENCODER_*_SIGN`.
- [ ] Turn each wheel exactly once by hand with `sudo ./balance_hwcheck enc`: set
      `ENCODER_COUNTS_PER_REV` (currently 1320).
- [ ] Find the smallest duty that turns each wheel: set `MOTOR_DEADBAND`.
- [ ] `sudo ./balance_hwcheck imu`: lean forward, tilt and rate go positive; read the tilt
      when balanced by hand: `IMU_TILT_OFFSET_DEG`.
- [ ] `sudo ./balance_hwcheck off` leaves every motor output at 0.
- [ ] Rebuild after changing `balance_config.h`.

## 5. Drive-only on stabilizers (the demo fallback)

- [ ] `sudo ./balance_demo 0 drive` (wheels off the ground first): `wheels=` follows `fwd=`,
      turning makes one wheel faster, standing still makes no noise. Then on the floor.

## 6. The whole robot, started by hand

- [ ] `sudo ROBOT_DRIVE_ONLY=1 ./robot` (on stabilizers) from `~/robot-pkg`. The log shows
      every module starting and `robot running`.
- [ ] Laptop browser: `http://192.168.7.2:8080` shows the live camera picture with a box on
      the tag. Unlock with the token printed in the log (or `ROBOT_WEB_TOKEN`).
- [ ] Press **Follow** with someone wearing the tag at about 3 m: the robot drives toward
      them and turns to keep them centred, stopping at the set distance (1.5 m).
- [ ] Walk out of view: it turns toward where you went for 4 s, then waits; walk back in
      and it follows again.
- [ ] Two people with different tags: click the other one on the page; the robot switches.
- [ ] Push the controller stick while following: it drives from the controller; let go and
      it follows again after 1 s.
- [ ] Say "stop": it stops (balances in place / stands still) even with the stick held;
      Menu (START) or "follow me" resumes.
- [ ] Press **B**: motors off (log: `KILLED`). Menu re-arms.
- [ ] Close the browser tab: the robot stops (log: `No controlling browser left`).
- [ ] Ctrl+C: everything shuts down, motors off.

## 7. Starting on its own (systemd)

- [ ] `sudo sh deploy/install.sh` (from `~/robot-pkg`), then edit `/opt/robot/robot.env`
      (`ROBOT_DRIVE_ONLY`, `ROBOT_VOICE_DEVICE`) and `sudo systemctl restart robot`.
- [ ] Reboot the board: the robot comes up by itself (`sudo journalctl -u robot -f`).
- [ ] Freeze test: `sudo kill -STOP $(pidof robot)`: within about 10 s the log shows a
      watchdog timeout and a fresh start, and the motors were zeroed in between.
- [ ] For development, `sudo systemctl disable --now robot` stops it starting at boot.

## 8. Balancing (when the chassis is built)

- [ ] `sudo ./balance_demo 0 hold` with someone ready to catch it; tune per
      src/balance/README.md ("Tuning on the real robot"), gains on the command line.
- [ ] Then `ROBOT_DRIVE_ONLY=0` and repeat step 6 balancing.
