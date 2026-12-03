# Building, deploying and developing HUSS

Everything needed to build the HUSS software, put it on a BeagleY-AI and work on it without the robot. For what the robot is and how it works, see the [main README](../README.md).

- [Requirements](#requirements)
- [Host build (PC, simulated robot)](#host-build-pc-simulated-robot)
- [Building for the BeagleY-AI](#building-for-the-beagley-ai)
- [Running on the board](#running-on-the-board)
- [Running the robot on its own (systemd)](#running-the-robot-on-its-own-systemd)
- [Configuration](#configuration)
- [Webpage: security](#webpage-security)
- [Webpage: developing without the robot](#webpage-developing-without-the-robot)
- [Video: GStreamer fallback](#video-gstreamer-fallback)

## Requirements

- Linux (tested on Debian 12 on the PC and Debian 13 on the board), CMake 3.18+, GCC.
- The Web module needs libwebsockets, json-c and pkg-config:

  ```sh
  sudo apt install pkg-config libwebsockets-dev libjson-c-dev
  ```

- Voice commands are optional. They run only when `ROBOT_VOICE_DEVICE` is set, and need PocketSphinx, FFmpeg and `arecord` (alsa-utils) on the board. See [src/voice/README.md](../src/voice/README.md).
- The AprilTag detector and the JPEG encoder are vendored in `third_party/`, so there is nothing else to install.

The build uses `-Wall -Wextra -Werror`, so a warning fails it.

## Host build (PC, simulated robot)

On a PC, Balance runs a physics simulation of the robot instead of the real hardware (`-DBALANCE_HW=sim`, the default off the board), so the whole program can run and be tested without a robot.

```sh
cmake -S . -B build-host
cmake --build build-host -j
(cd build-host && ctest --output-on-failure)   # all unit and simulation tests
./build-host/fake_demo                         # real Behaviour, fake everything else, 10 s
./build-host/balance_demo 10 hold              # the balance controller on the simulated robot
```

PC builds default to Debug; board builds (cross or native ARM64) default to Release, because a Debug build runs the tag detector about 4.7x slower on the board.

## Building for the BeagleY-AI

### Natively on the board

The simplest way. On the board, install the libraries above, then use the host commands (`cmake -S . -B build && cmake --build build -j4`). On ARM64 the configure step picks the real hardware; check that it prints `Balance hardware backend: linux`.

### Cross-compiling

```sh
sudo apt install gcc-aarch64-linux-gnu            # once
cmake -S . -B build-bby -DCMAKE_TOOLCHAIN_FILE=cmake/aarch64-toolchain.cmake
cmake --build build-bby -j
```

This builds `build-bby/robot` and the hardware tools for ARM64. Tests and demos with fake data are host-only.

The cross build links the board's libwebsockets and json-c, so it needs an ARM64 **sysroot** containing them. The toolchain file uses `-DBBY_SYSROOT=<dir>`, else the `BBY_SYSROOT` environment variable, else `~/arm64-sysroot-trixie` if it exists, else the system's arm64 multiarch packages.

**Use a sysroot copied from the board, not the multiarch packages.** A Debian 12 PC has libwebsockets 4.1 (`libwebsockets.so.17`), but the board's Debian 13 has 4.3 (`libwebsockets.so.19`). A multiarch build links fine and then fails to run on the board. Check what you got with `readelf -d build-bby/robot | grep NEEDED`: it should list `libwebsockets.so.19`.

#### Making the sysroot (once)

On the board: `sudo apt install libwebsockets-dev libjson-c-dev`. Then on the PC copy only what the build reads, with `tar` over `ssh` so symbolic links stay links:

```sh
mkdir -p ~/arm64-sysroot-trixie
ssh <user>@192.168.7.2 'tar -C / -cf - usr/include usr/lib/aarch64-linux-gnu usr/lib/ld-linux-aarch64.so.1' \
    | tar -C ~/arm64-sysroot-trixie -xf -
ln -s usr/lib ~/arm64-sysroot-trixie/lib      # skip if the link already exists
```

- `usr/include` holds the headers, and `usr/lib/aarch64-linux-gnu` the libraries plus the `pkgconfig/` files CMake uses to find them. Together with the loader link this is about 75 MB; the rest of `/usr/lib` is never read.
- The `lib -> usr/lib` link is needed because the C library's `libc.so` linker script refers to `/lib/aarch64-linux-gnu/libc.so.6`, which inside a sysroot resolves under `<sysroot>/lib`. Without it the link fails with `ld: cannot find /lib/aarch64-linux-gnu/libm.so.6 inside <sysroot>`.

## Running on the board

`cmake --install` puts `robot`, the hardware tools, the webpage (`static/`) and `deploy/` into one folder:

```sh
cmake --install build-bby --prefix ~/robot-pkg
scp -r ~/robot-pkg <user>@192.168.7.2:~/
```

On the board, set up the camera once per boot, then start the robot:

```sh
cd ~/robot-pkg
sudo sh deploy/camera_setup.sh
sudo ./robot          # sudo so the control threads can use SCHED_FIFO and mlockall
```

Without `sudo` it still runs, but prints a warning and the control loop runs as a normal thread.

`robot` serves the webpage from the `static/` folder in the **current working directory**, so start it from the install folder. Then open `http://<board address>:8080`. The same works on the PC: `cmake --install build-host --prefix /tmp/robot && cd /tmp/robot && ./robot`, then `http://localhost:8080`.

The camera needs a device tree overlay that the board's 7.2 kernel doesn't ship. Install it once with `sudo bash deploy/vision_check.sh overlay` and reboot; `sudo bash deploy/vision_check.sh test` then walks through the camera checks. See [src/vision/README.md](../src/vision/README.md).

## Running the robot on its own (systemd)

For the demo the robot runs from the board's SD card, starts at power-on and is restarted if it crashes or hangs:

```sh
sudo sh ~/robot-pkg/deploy/install.sh      # installs to /opt/robot, enables and starts robot.service
```

- **Settings:** `/opt/robot/robot.env`. Put the webpage token in `/opt/robot/web_token`. A reinstall overwrites neither.
- **Log:** `sudo journalctl -u robot -f`. **After a new build:** run `install.sh` again. **Stop it starting at boot:** `sudo systemctl disable --now robot`.
- **Watchdog:** `robot` sends systemd `WATCHDOG=1` twice a second, but only while Balance and Behaviour are still publishing. If either hangs, or the whole program freezes, systemd kills it after 3 s and restarts it 2 s later. If Balance is the one that hung, `robot` turns the motors off itself first. The service also zeroes the motor outputs before every start and after every stop (`balance_hwcheck off`), because sysfs PWM keeps its last duty cycle when a program dies. A silent Vision or Web is only logged: the robot keeps balancing and the controller keeps working. Tested by freezing the program with `kill -STOP`.
- `deploy/camera_setup.sh` runs before every start.

## Configuration

Environment variables (set in `/opt/robot/robot.env` for the service):

| Variable | Meaning |
|---|---|
| `ROBOT_DRIVE_ONLY=1` | Don't balance: drive the wheels at the commanded speed. The robot must rest on stabilizer wheels. Everything else works the same. |
| `ROBOT_VOICE_DEVICE` | ALSA device of the microphone, e.g. `plughw:CARD=Device,DEV=0`. Use the card name: the card number can change after a reboot. Empty = no voice. |
| `WEB_BIND` | Only listen on this interface or address (e.g. `usb0`, `wlan0`). Empty = every interface. |
| `ROBOT_WEB_TOKEN` / `ROBOT_WEB_TOKEN_FILE` | The webpage control token, or a file holding it. |
| `WEB_VIDEO_SOURCE=tcp` | Take the page's video from a GStreamer stream instead of Vision (below). |

Robot constants (pins, wheel size, controller gains, limits) are in `src/balance/balance_config.h`, `src/behaviour/behaviour_config.h` and `src/vision/frame_source.h`. Hardware bring-up and tuning are described in [src/balance/README.md](../src/balance/README.md) and [hardware.md](hardware.md).

## Webpage: security

The webpage and the robot talk over a WebSocket on port 8080. Without protection, anyone on the network, or any web page open in a browser on it, could drive the robot, so:

- **Control needs a token.** Anyone can watch and anyone can press **Stop**, because stopping is always safe. Follow, Manual, the settings and clicking on a person need the token, typed into the page ("Unlock control"). It comes from `ROBOT_WEB_TOKEN`, else a one-line `web_token` file in the working directory (or `ROBOT_WEB_TOKEN_FILE`), else a random one printed at start-up. A chosen token must be 8-64 characters. It is never logged and `web_token` is git-ignored.
- **Brute-force limits:** 5 wrong tokens close the connection; 10 in a row from anyone disable unlocking for 30 s. At most 8 browsers at once.
- **Only the robot's own page can open the WebSocket:** the browser's `Origin` must match the address the page was opened from.
- **Fail-safe:** only an unlocked page sends the "someone is there" heartbeat (every 500 ms). If it stops for 2 s, or the last unlocked page closes, the robot goes to STOP. A reloaded page does not silently resume following.
- **Known limits:** plain HTTP and `ws://`, so on a shared network the token could be sniffed. Use the USB link or a private hotspot, and `WEB_BIND` to limit the interface.

Message formats are in [interfaces.md](interfaces.md).

## Webpage: developing without the robot

`web_demo` (host build only) runs the real Web module with **simulated** detection boxes and a simulated camera picture, sent through the same JPEG encoder as on the robot. It starts no motors, Balance or Behaviour; it only prints the clicks and mode changes it would send on. Like `robot`, it serves `static/` from its working directory:

```sh
cmake --build build-host --target web_demo
cd src/web && ../../build-host/web_demo        # then open http://localhost:8080/?demo=1
```

With `?demo=1` the page shows "SIMULATED DATA" banners so fake boxes can't be mistaken for real ones. Opening `src/web/static/index.html` straight from disk animates fake boxes from `mock.js`, labelled the same way.

## Video: GStreamer fallback

In `robot`, Vision has the camera open, so Web makes the page's video itself: about 15 times a second it takes Vision's newest frame, JPEG-encodes it at 640x360 (`stb_image_write`, quality 70) on its own thread, only while a browser is connected, and sends it over the WebSocket tagged with Vision's frame number so the boxes line up.

Web can instead read an MJPEG stream from GStreamer, which is how the board's **e5010 hardware JPEG encoder** (`/dev/video2`, GStreamer `v4l2jpegenc`) was tested:

```sh
# on the board: hardware-encoded MJPEG test pattern on TCP port 5000
gst-launch-1.0 -v videotestsrc is-live=true ! video/x-raw,width=640,height=480,framerate=15/1 \
    ! videoconvert ! video/x-raw,format=NV12 ! v4l2jpegenc ! multipartmux ! tcpserversink host=0.0.0.0 port=5000 sync=false

# on a PC: show it
gst-launch-1.0 -v tcpclientsrc host=192.168.7.2 port=5000 ! multipartdemux ! jpegdec ! videoconvert ! autovideosink

# or show it in the webpage
WEB_VIDEO_SOURCE=tcp ./robot          # WEB_STREAM_HOST / WEB_STREAM_PORT change the default 127.0.0.1:5000
```
