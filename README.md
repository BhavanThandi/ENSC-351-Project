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

Note: This demonstrates hardware JPEG/MJPEG encoding, not H.264 encoding. The live video stream is currently separate from the robot control webpage.
