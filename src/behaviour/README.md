# Behaviour and controller

## Behaviour

Decides what the robot does, 50 times a second, from Vision, Balance, the webpage, voice and the controller, and sends Balance a speed, a turn rate, a camera pitch and `enable`.

| File | What it does |
|---|---|
| `behaviour.c` | The module thread: read every mailbox (with its publish time), run the logic, publish to Balance, log mode changes |
| `behaviour_logic.c` | All the rules, with no threads or I/O (modes, stop rules, following, searching, controller override) |
| `behaviour_config.h` | Every number: speeds, gains, deadbands, timeouts |

Modes: **STOP** (balance in place, the default), **FOLLOW**, **SEARCH** (target lost: turn toward where it was last seen for 4 s, then wait), **MANUAL** (controller) and **KILLED** (motors off, controller B; START re-arms). STOP never turns the motors off, so stopping never makes the robot fall. The full list of rules is at the top of `behaviour_logic.h`, and the table in the top-level README ("What the robot does") shows them from the user's side. Every rule has a test in `tests/test_behaviour_logic.c`.

Following: turn rate = −60°/s × `offset_x` (60°/s at the image edge, ignored within ±0.05 of centre); speed = 0.5 × (distance − set distance) outside a ±0.15 m deadband, at most 0.4 m/s forward and 0.2 m/s backward. Turn commands are rate-limited; Balance ramps the speed. Tune these in `behaviour_config.h` once the robot follows on the floor.

To see Behaviour work without hardware: `./build-host/fake_demo` (real Behaviour, fake everything else), or the full `robot` on the host.
## Controller

Reads a game controller (Xbox or PlayStation, Bluetooth or USB) through Linux evdev (`/dev/input/event*`) and publishes `controller_to_behaviour_t` for Behaviour (see [docs/interfaces.md](../../docs/interfaces.md)).

| File | What it does |
|---|---|
| `controller.c` | The module thread: find/open the pad, read it, publish at 50 Hz, reconnect |
| `controller_evdev.c` | Device I/O: scan `/dev/input`, read axis ranges and state (ioctls), the read loop |
| `controller_map.c` | Pure mapping (no I/O): events → sticks −1..1 and `CTRL_BTN_*` bits |
| `tools/controller_demo.c` | Bring-up tool: runs only the controller module and prints what it publishes |

Tests: `tests/test_controller_map.c` (mapping, the read loop fed through a pipe, and the no-controller heartbeat). `ctest` also runs `controller_demo` for 1 s with no controller.

### How it behaves

- **Finding the pad.** With `CONTROLLER_DEVICE` set it opens that device. Otherwise it picks the first `/dev/input/eventN` (lowest N) that has `ABS_X`, `ABS_Y` and `BTN_SOUTH`, so keyboards, mice and a PlayStation pad's motion-sensor/touchpad devices are skipped. It prints the device name once when it connects.
- **50 Hz heartbeat.** The latest state is published every 20 ms even if nothing changed (a held stick sends no events; Behaviour treats input older than 250 ms as stale). With no controller it publishes `connected = false` with zero sticks and buttons at the same rate.
- **Disconnect / reconnect.** When the pad turns off or Bluetooth drops, the device disappears: the module prints `disconnected`, publishes `connected = false`, and looks for a pad once a second. It is fine to start `robot` with no controller; it says so once and keeps looking quietly.
- **Sticks.** Scaled from each axis's own range (wired xpad: −32768..32767; Bluetooth HID: 0..65535) to −1..1 around the centre and clamped. y is flipped so pushed forward = +1. Values within ±0.02 of centre are reported as 0; the real deadzone is Behaviour's. Left stick = `ABS_X`/`ABS_Y`, right stick = `ABS_RX`/`ABS_RY` (or `ABS_Z`/`ABS_RZ` on pads that have no `ABS_RX` but report triggers as `ABS_BRAKE`/`ABS_GAS`).
- **Out of range.** If a Bluetooth pad goes out of range (rather than being turned off), the kernel may keep its event device, and the last stick values, for a few seconds until the Bluetooth link supervision timeout. During that time it still looks `connected`, so releasing the stick or pressing **B** (`EAST`, Behaviour's kill button) is the reliable way to stop.
- **First report.** Bluetooth HID pads can report every axis as 0 (which reads as full left / full forward) until they send their first input report. Sticks and buttons are published as zero until the first `SYN_REPORT` arrives (`connected` is already true).
- **Lost events.** On `SYN_DROPPED` (the kernel's buffer overflowed) it ignores events up to the next `SYN_REPORT`, then re-reads every axis and button from the device. If that re-read fails, the pad is treated as disconnected.

### Buttons

Named by position, so the same bit means the same place on any pad:

| Bit | evdev code | Xbox | PlayStation |
|---|---|---|---|
| `CTRL_BTN_SOUTH` | `BTN_SOUTH` (= `BTN_A`) | A | Cross |
| `CTRL_BTN_EAST` | `BTN_EAST` (= `BTN_B`) | B | Circle |
| `CTRL_BTN_WEST` | PlayStation: `BTN_WEST`; Xbox: `BTN_X` (swapped, see below) | X | Square |
| `CTRL_BTN_NORTH` | PlayStation: `BTN_NORTH`; Xbox: `BTN_Y` (swapped, see below) | Y | Triangle |
| `CTRL_BTN_L1` / `R1` | `BTN_TL` / `BTN_TR` | LB / RB | L1 / R1 |
| `CTRL_BTN_L2` | `ABS_Z` or `ABS_BRAKE` past half travel, or `BTN_TL2` | LT | L2 |
| `CTRL_BTN_R2` | `ABS_RZ` or `ABS_GAS` past half travel, or `BTN_TR2` | RT | R2 |
| `CTRL_BTN_SELECT` | `BTN_SELECT` | View | Share / Create |
| `CTRL_BTN_START` | `BTN_START` | Menu | Options |

**North/West swap.** In the kernel headers `BTN_NORTH` is the same code as `BTN_X` (0x133) and `BTN_WEST` the same as `BTN_Y` (0x134). The kernel's gamepad convention (`Documentation/input/gamepad.rst`) says `BTN_NORTH` is the *top* button and `BTN_WEST` the *left* one, and `hid-playstation` follows it. Every Xbox driver does not: `xpad` (USB), `hid-microsoft`/`hid-generic` (Bluetooth) and `xpadneo` all send `BTN_X` for the left **X** button and `BTN_Y` for the top **Y** button, which read positionally would be swapped. So the module checks the device's vendor ID (`EVIOCGID`) and swaps the two for Microsoft pads (vendor `0x045e`), printing `Xbox pad: swapping X/Y to positional` when it connects. `CONTROLLER_SWAP_NORTH_WEST` overrides this either way. Check with `controller_demo`: Xbox **X** (left) should show `WEST` and **Y** (top) `NORTH`.

**Old Xbox One S firmware.** Under `hid-generic`, Menu and View may arrive as `BTN_TR`/`BTN_TL` (so they light up `R1`/`L1`) instead of `BTN_START`/`BTN_SELECT`. Check with `controller_demo -r`; updating the pad's firmware (Xbox Accessories app) or using xpadneo fixes it.

### Environment variables

| Variable | Effect |
|---|---|
| `CONTROLLER_DEVICE=/dev/input/eventN` | Use this device instead of searching (handy if two pads are paired). A `/dev/input/by-id/...-event-joystick` path (USB) keeps working if the numbers change |
| `CONTROLLER_SWAP_NORTH_WEST` | Unset: swap `BTN_NORTH`/`BTN_WEST` for Xbox pads only (see above). `1`: always swap. `0`: never swap |
| `CONTROLLER_DEBUG=1` | Print the evdev code and resulting bit of every button press |

The input devices belong to root and the `input` group. `robot` runs as root on the board; to use `controller_demo` as a normal user, `sudo usermod -aG input $USER` and log in again.

### Pairing an Xbox controller (Debian, `bluetoothctl`)

1. Turn the pad on (Xbox button), then hold the small pair button on its top edge until the Xbox logo flashes quickly.
2. On the board:
   ```sh
   bluetoothctl
   power on
   agent on
   default-agent
   scan on                 # wait for "Xbox Wireless Controller" and note its address
   pair XX:XX:XX:XX:XX:XX
   trust XX:XX:XX:XX:XX:XX # reconnect by itself next time it's turned on
   connect XX:XX:XX:XX:XX:XX
   scan off
   quit
   ```
3. Check that it appeared: `grep -A4 -i xbox /proc/bus/input/devices` (look for an `eventN` handler).

If it pairs but keeps disconnecting, or never shows up as an input device:
- Older Xbox One pads over Bluetooth Classic need ERTM off: `echo Y | sudo tee /sys/module/bluetooth/parameters/disable_ertm` (to keep it, put `options bluetooth disable_ertm=1` in `/etc/modprobe.d/xbox.conf`). Updating the pad's firmware (Xbox Accessories app) to the BLE firmware avoids this.
- The out-of-tree [xpadneo](https://github.com/atar-axis/xpadneo) driver gives the most complete Xbox Bluetooth support; this code works with it, `hid-microsoft` or `hid-generic` alike.

A **USB cable** works too (the `xpad` driver for Xbox, `hid-playstation` for PlayStation): it is the same evdev code path. An Xbox pad on `xpad` still reports X/Y the non-positional way; the automatic swap covers it because the vendor ID is the same. A PlayStation pad pairs the same way (hold Share/Create + PS until the light bar flashes).

### Checking a pad with `controller_demo`

Built for the host and the board next to `robot`:

```sh
./controller_demo                         # search /dev/input, Ctrl+C to stop
./controller_demo -r                      # also print each button's evdev code
./controller_demo /dev/input/event5       # a specific device
CONTROLLER_SWAP_NORTH_WEST=1 ./controller_demo
```

It prints `connected`, both sticks, how old the latest publish is and the pressed buttons 10 times a second; the module prints the device name when it connects. Check:
- left stick pushed **forward** gives `L(+0.00, +1.00)`, **right** gives `L(+1.00, +0.00)`; same for the right stick;
- each button in the table above lights the right name, especially X/Y (left/top), and LT/RT show `L2`/`R2` past half travel;
- turning the pad off shows `connected=0` within a moment and turning it back on reconnects within about a second.
