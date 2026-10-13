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

## Team conventions

- Work on a branch per feature, e.g. `vision/detection`, and open a pull request into `main`.
- Don't change files in `include/interfaces/` without telling the team.
- Run the host build before pushing. It uses `-Werror`, so warnings fail the build.
