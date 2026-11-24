# ENSC 351 Project: Self-Balancing Person-Following Robot

A two-wheeled self-balancing robot on the BeagleY-AI that detects people with the board's AI accelerator, locks onto one, and follows them at a set distance, re-identifying and searching for them if they're lost. A webpage shows a live stream with detection boxes and click-to-switch targeting, while a Bluetooth controller and voice commands give manual and hands-free control.

## Team

| Role | Owner | Code |
|---|---|---|
| Balance and Motors | Bhavan | `src/balance/` |
| Vision | Ishaan | `src/vision/` |
| Behaviour and Safety (incl. Bluetooth controller) | Albert | `src/behaviour/` |
| Web and Streaming (incl. click-to-switch matching) | Joban | `src/web/` |
| Re-identification and Voice commands | Noah | `src/reid/`, `src/voice/` |

## Layout

```
include/interfaces/   structs passed between modules (one header per interface)
include/common/       mailbox, time helpers, thread helper
src/common/           their implementations
src/<module>/         each module: <module>.h (public API) and <module>.c
src/web/static/       webpage (index.html, app.js)
src/app/main.c        creates the mailboxes, starts every module, handles Ctrl+C
fake/                 fake data for every interface
tests/                host-only tests and fake_demo
cmake/                cross-compile toolchain file
docs/interfaces.md    what every struct field means
```

Every module has `<module>_init(io)`, `<module>_start()`, `<module>_stop()` and `<module>_cleanup()`. Modules only talk through mailboxes (see [docs/interfaces.md](docs/interfaces.md)). Search for `TODO(<your name>)` to find your work.

Balance has its own guide, including hardware bring-up and tuning: [src/balance/README.md](src/balance/README.md). On the host build it runs on a simulated robot (`-DBALANCE_HW=sim`); the cross build uses the real hardware (`linux`).

## Building

Needs CMake 3.18+ and GCC on Linux (your PC or VM). Builds go in out-of-tree folders, which git ignores.

The Web module also needs libwebsockets, json-c and pkg-config:

```sh
sudo apt install pkg-config libwebsockets-dev libjson-c-dev   # once, for the host build
```

Voice commands are optional: they only run when `ROBOT_VOICE_DEVICE` is set, and need PocketSphinx, FFmpeg and `arecord` (alsa-utils) on the board. See [src/voice/README.md](src/voice/README.md).

### Host build (your PC)

```sh
cmake -S . -B build-host
cmake --build build-host
(cd build-host && ctest --output-on-failure)      # mailbox + fake data tests
./build-host/fake_demo                            # real Behaviour + fake everything else, 10 s
```

### Cross build (BeagleY-AI)

```sh
sudo apt install gcc-aarch64-linux-gnu            # once
cmake -S . -B build-bby -DCMAKE_TOOLCHAIN_FILE=cmake/aarch64-toolchain.cmake
cmake --build build-bby
```

This builds `build-bby/robot` for ARM64. Tests and `fake_demo` are host-only.

The cross build links the board's libwebsockets and json-c, so it needs an ARM64 sysroot containing them (the toolchain file points pkg-config at it, never at the host's x86-64 libraries). The toolchain file uses `-DBBY_SYSROOT=<dir>`, else the `BBY_SYSROOT` environment variable, else `~/arm64-sysroot-trixie` if it exists, else the system's arm64 multiarch packages.

**Use a sysroot copied from the BeagleY-AI, not the multiarch packages.** The course VM is Debian 12 with libwebsockets 4.1.x (`libwebsockets.so.17`), but the board is Debian 13 with libwebsockets 4.3.x (`libwebsockets.so.19`). A multiarch build links fine on the VM and can then fail to run on the board because the library versions differ. A sysroot from the board has the same libraries as the board. After a build you can check which one you got: `readelf -d build-bby/robot | grep NEEDED` should list `libwebsockets.so.19`.

#### Making the board sysroot (once)

On the board, make sure the development files are installed (`libc6-dev` is already there if you can compile on the board):

```sh
sudo apt install libwebsockets-dev libjson-c-dev
```

On the host, copy only what the build reads, with `tar` over `ssh`, which copies symbolic links as links (the sysroot needs them, for example `libwebsockets.so` pointing at `libwebsockets.so.19`). Use your usual board login for `<user>`:

```sh
mkdir -p ~/arm64-sysroot-trixie
ssh <user>@192.168.7.2 'tar -C / -cf - usr/include usr/lib/aarch64-linux-gnu usr/lib/ld-linux-aarch64.so.1' \
    | tar -C ~/arm64-sysroot-trixie -xf -
ln -s usr/lib ~/arm64-sysroot-trixie/lib      # see below; skip it if the link already exists
```

- `/usr/include` holds the headers (libwebsockets, json-c, the C library).
- `/usr/lib/aarch64-linux-gnu` holds the libraries to link (libwebsockets, json-c, libc, libm, `crt1.o`) and the `pkgconfig/` files that CMake uses to find them.
- `/usr/lib/ld-linux-aarch64.so.1` is a link to the dynamic loader, which the C library's `libc.so` linker script refers to.
- You do not need to copy all of `/usr/lib`. The rest is libraries for the board's other programs, which this build never reads, so copying it only makes the sysroot much larger. The three paths above come to about 75 MB.
- The `lib -> usr/lib` link is needed because the `libc.so` linker script refers to `/lib/aarch64-linux-gnu/libc.so.6` and `/lib/ld-linux-aarch64.so.1`, and inside a sysroot those paths resolve under `<sysroot>/lib`. On the board `/lib` is already a link to `usr/lib`, but copying only `/usr/...` does not bring it along. Without it the link step fails with `ld: cannot find /lib/aarch64-linux-gnu/libm.so.6 inside <sysroot>`. If your sysroot has no `lib` yet, create it with `ln -s usr/lib <sysroot>/lib`.

Then use it with the existing cross build:

```sh
# ~/arm64-sysroot-trixie is picked up automatically
cmake -S . -B build-bby -DCMAKE_TOOLCHAIN_FILE=cmake/aarch64-toolchain.cmake
cmake --build build-bby

# a sysroot somewhere else
cmake -S . -B build-bby -DCMAKE_TOOLCHAIN_FILE=cmake/aarch64-toolchain.cmake -DBBY_SYSROOT=/path/to/sysroot
# or: export BBY_SYSROOT=/path/to/sysroot
```

You can also build natively on the board with the host instructions above.

## Running on the board (NFS)

Uses the course NFS setup: `~/ensc351/public` on the host is mounted at `/mnt/remote` on the board (board at `192.168.7.2` over USB).

```sh
# on the host: copy the program and webpage into the NFS share
cmake --install build-bby --prefix ~/ensc351/public/robot

# on the board
cd /mnt/remote/robot
sudo ./robot          # sudo so the balance thread can use SCHED_FIFO
```

Without `sudo` it still runs, but prints a warning and the balance loop runs as a normal thread.

### Starting the webpage

`robot` serves the webpage from a folder called `static/` in the **current working directory** it is started from, not from `src/web/static/` and not from the folder the program is in. So running `./build-host/robot` from the repository root (or from the build folder) starts fine, but every page request, including `http://localhost:8080/`, answers `404 Not Found`, because there is no `static/` there.

Start `robot` from a folder that has `static/` next to it. `cmake --install` copies `robot` and `static/` together into one folder, which is what the board steps above use (`cd /mnt/remote/robot`). The same works on the host:

```sh
cmake --install build-host --prefix /tmp/robot
cd /tmp/robot && ./robot
```

Then open `http://localhost:8080` in a browser on the host, or `http://192.168.7.2:8080` from the host PC when `robot` is running on the board. While developing the webpage you can also start the host build from `src/web/`, which has `static/` in it: `cd src/web && ../../build-host/robot`.

## Running the robot on its own (systemd service)

For the demo the robot can't depend on the laptop: `robot` lives on the board's SD card, starts at power-on, and is restarted if it crashes or hangs. `deploy/` has everything:

```sh
# on the host: package the cross build (robot, tools, static/, deploy/) and copy it over
cmake --install build-bby --prefix ~/robot-pkg
scp -r ~/robot-pkg <user>@192.168.7.2:~/

# on the board: install to /opt/robot, enable at boot and start it
sudo sh ~/robot-pkg/deploy/install.sh
```

- **Settings** are in `/opt/robot/robot.env` (drive-only mode, microphone, `WEB_BIND`, ...). Put the webpage token in `/opt/robot/web_token`. Neither file is overwritten by a reinstall.
- **Log:** `sudo journalctl -u robot -f`. **Restart after a new build:** run `install.sh` again. **Stop it starting at boot** (for development with `sudo ./robot` by hand): `sudo systemctl disable --now robot`.
- **Watchdog:** `robot` tells systemd it is alive twice a second, but only while Balance and Behaviour are still publishing. If either hangs, or the whole program freezes, systemd kills it and starts it again: about 3 s to notice, 2 s before restarting, then the camera setup and the 2.5 s gyro calibration (tested in the VM: `kill -STOP` the process and it comes back on its own). If Balance is the one that hung, `robot` turns the motors off itself first, and the service zeroes the motor outputs before every start and after every stop (`balance_hwcheck off`), because the PWM outputs keep their last value when a program dies. A silent Vision or Web is only logged; the robot keeps balancing and the controller keeps working.
- The camera setup (`beagle-camera-setup`) runs before every start.

### What the robot does

| Situation | Robot |
|---|---|
| Starts, nobody connected | **STOP**: balances in place (if stood upright), wheels still |
| Webpage **Follow** + target visible | follows: turns to keep the target centred, drives to keep the set distance, camera follows the target up/down |
| Webpage **Follow**, target lost | turns slowly toward where it was last seen for 4 s, then waits in place; follows again when it reappears |
| Webpage **Manual** | drives from the controller; STOP if the controller is off |
| Controller left stick moved (any mode) | drives from the controller (it always overrides following); back to the previous mode 1 s after letting go |
| Controller **B** (Xbox) / Circle (PlayStation) | **kill**: motors off (a balancing robot falls). **START** re-arms |
| Voice "stop" / "stay" | STOP (balance in place), even while someone holds the controller stick. Latched until the page is switched to Stop (press Stop, then Follow), "follow me", or START |
| Fall | motors off; when stood back up it balances in place but doesn't drive off (latched like voice stop) |
| Webpage closed or silent | STOP (the controller still drives) |
| Balance silent | STOP |

**STOP never turns the motors off**, so stopping never makes the robot fall over; only the kill button and a fall do. The rules are in `src/behaviour/behaviour_logic.h` and every one has a test in `tests/test_behaviour_logic.c`.

### Drive-only mode (stabilizer wheels)

Before balancing is tuned, set `ROBOT_DRIVE_ONLY=1` in `robot.env` (or `ROBOT_DRIVE_ONLY=1 sudo ./robot`; for Balance alone, `sudo ./balance_demo 0 drive`). Balance then just drives the wheels at the commanded speed and turn rate (a speed loop per wheel) and never balances, so the robot must rest on stabilizer wheels. Everything else (following, the controller, the webpage, voice) works the same. Only the motors and encoders are needed; it runs without the IMU or the camera servo.

## Team conventions

- Work on a branch per feature, e.g. `vision/detection`, and open a pull request into `main`.
- Don't change files in `include/interfaces/` without telling the team.
- Run the host build before pushing. It uses `-Werror`, so warnings fail the build.


## GStreamer Hardware-Encoded Test Pattern

The BeagleY-AI was tested using GStreamer to generate and stream a hardware-encoded MJPEG video test pattern.

### Hardware Encoder

The board's e5010 JPEG hardware encoder is available through `/dev/video2` and the GStreamer `v4l2jpegenc` element.

Hardware encoding was verified using GStreamer debug output showing that `v4l2jpegenc` successfully opened the e5010 device.

### Start Streaming on BeagleY-AI

Run:

    gst-launch-1.0 -v videotestsrc is-live=true ! video/x-raw,width=640,height=480,framerate=15/1 ! videoconvert ! video/x-raw,format=NV12 ! v4l2jpegenc ! multipartmux ! tcpserversink host=0.0.0.0 port=5000 sync=false

This starts a continuous hardware-encoded MJPEG test-pattern stream over TCP port 5000.

### Receive Stream on Debian VM

Run:

    gst-launch-1.0 -v tcpclientsrc host=192.168.7.2 port=5000 ! multipartdemux ! jpegdec ! videoconvert ! autovideosink

This receives the video from the BeagleY-AI and displays the moving test pattern in a window.

### Verification

The test was successfully completed on October 16, 2026.

- BeagleY-AI hardware JPEG encoder: e5010 (/dev/video2)
- Resolution: 640x480
- Frame rate: 15 FPS
- Transport: TCP port 5000
- Receiver: Debian VM over USB Ethernet
- Result: Live GStreamer test pattern displayed successfully

Note: This demonstrates hardware JPEG/MJPEG encoding, not H.264 encoding.

### Showing the stream in the webpage

In `robot`, Vision has the camera open, so a GStreamer pipeline can't use it at the same time. Web therefore makes the video itself: about 15 times a second it takes Vision's newest frame (640x360, `vision_copy_latest_frame`), encodes it as a JPEG on its own thread (`stb_image_write`, vendored in `third_party/stb`; nothing to install; only while a browser is connected), and pushes it to every open browser over the WebSocket, tagged with Vision's frame number so the boxes line up with the picture. Just start `robot` and open `http://192.168.7.2:8080` from the host. If Vision has no frames (no camera, or it stopped) the page says "no signal".

The GStreamer stream is still supported as a fallback, e.g. to check the test pattern above in the page without Vision: start `robot` (or `web_demo`) with `WEB_VIDEO_SOURCE=tcp` and Web connects to the pipeline as a TCP client instead (default `127.0.0.1:5000`; `WEB_STREAM_HOST` / `WEB_STREAM_PORT` change it), retrying until it is up. Message formats are in [docs/interfaces.md](docs/interfaces.md).

### Security: who can control the robot

The webpage and the robot talk over a WebSocket on port 8080. Without protection, anyone on the network (or any web page open in a browser on it) could connect and drive the robot, so:

- **Control needs a token.** Anyone can watch, and anyone can press **Stop** (stopping is always safe). Follow, Manual, the settings and clicking on a person need the control token, which you type into the page ("Unlock control"). The token comes from, in order: the `ROBOT_WEB_TOKEN` environment variable; a one-line file `web_token` in the folder `robot` is started from (git ignores it; or point `ROBOT_WEB_TOKEN_FILE` at another file); otherwise a random one is made up and printed on the robot's console at start-up (`[web] Control token for this run: ...`). A chosen token must be 8-64 characters. The token is never stored in git and never logged.
- **Only the robot's own page can open the WebSocket.** A page from any other website is refused (the browser's `Origin` must match the address you used to open the robot's page).
- **Fail-safe:** only an unlocked browser keeps the robot's "someone is there" heartbeat alive, and the robot stops when the last unlocked browser disconnects. A reloaded page does not silently resume Follow.
- **Limit who can reach it:** `WEB_BIND=<interface or IP>` makes the server listen on that network only, e.g. `WEB_BIND=usb0` (or `192.168.7.2`) for just the USB link to the host. If it matches no interface the robot refuses to start rather than listening everywhere.
- **Known limits:** the page and WebSocket are plain HTTP/`ws://`, so on a shared Wi-Fi network the token could be read by someone else on it; use the USB link or a private hotspot. Anyone who can reach the port can keep sending STOP, or fill the 8 connection slots; that is a nuisance, not a danger.

### Developing the webpage on the host (fake boxes)

`web_demo` (host build only) runs the real Web module with **simulated** detection boxes (the fake scene from `fake/`) and a **simulated** camera picture drawn from those boxes (a filled "person" under each box, with "SIMULATED" and the frame number on it), sent through the same encoder as on the robot. It does not start `robot`, Behaviour, Balance, the controller or any motor; it only prints the clicks and mode changes it would send on. It prints the control token on start (or set `ROBOT_WEB_TOKEN`). Like `robot`, it serves `static/` from the folder it is started in, so start it from `src/web`:

```sh
cmake -S . -B build-host
cmake --build build-host --target web_demo
cd src/web && ../../build-host/web_demo        # then open http://localhost:8080/?demo=1
# or, to show a GStreamer test pattern instead of the simulated picture:
gst-launch-1.0 videotestsrc is-live=true ! video/x-raw,width=640,height=480,framerate=15/1 ! videoconvert ! jpegenc ! multipartmux ! tcpserversink host=127.0.0.1 port=5000 sync=false &
cd src/web && WEB_VIDEO_SOURCE=tcp ../../build-host/web_demo
```

Open the page with `?demo=1` (the address `web_demo` prints). The page then shows a "SIMULATED DATA" banner, "SIMULATED DETECTIONS" on the picture and "receiving SIMULATED detections" in the status panel, so fake boxes cannot be mistaken for real ones. If you open `src/web/static/index.html` straight from disk, with no program running, the page animates fake boxes from `mock.js` and labels them the same way. When the page is served by `robot` (without `?demo`) every box, status and picture comes from the robot.
