# Module interfaces

Modules talk only through the structs in `include/interfaces/`, each passed through its own **mailbox** (`include/common/mailbox.h`). This page explains each struct. **Don't change anything in `include/interfaces/` without telling the team**: every module that reads the struct has to be rebuilt and may need changes.

## Conventions

| What | Unit / convention |
|---|---|
| Distance | metres (`_m`) |
| Speed | m/s (`_mps`) |
| Angles | degrees (`_deg`) |
| Turn rate | deg/s (`_dps`) |
| Time | `uint64_t timestamp_ns` from `time_now_ns()` (`CLOCK_MONOTONIC`) |
| Image positions | normalised 0–1, origin at the **top-left**, x to the right, y down |
| Person IDs | `int32_t`, real IDs are ≥ 1, `PERSON_ID_NONE` (-1) means nobody |
| Max people per frame | `MAX_PEOPLE` = 10 |

- Structs that come from a camera frame start with `uint32_t frame`. The others start with `uint64_t timestamp_ns`.
- **A zeroed struct is always safe.** Enums put the safe choice at 0 (`WEB_MODE_STOP`, `VOICE_CMD_NONE`), and `enable = false` means motors off. A module that hasn't heard anything yet can act on `{ 0 }`.
- Structs that might cross to the R5F core (`behaviour_to_balance_t`, `balance_to_behaviour_t`) contain no pointers.

## Mailboxes

A mailbox holds only the **newest** value; publishing overwrites it. Readers keep their own `last_seq` bookmark, so any number of threads can read the same mailbox, and `mailbox_read_latest()` tells each one whether something new arrived since it last looked. `main.c` creates one mailbox per interface and passes them to each module's `*_init()`.

There are two kinds of interface:

- **State**: published every loop, even when nothing changed. A missing update means the sender is stuck or dead. Check the age with the `timestamp_ns` that `mailbox_read_latest()` returns.
- **Event**: published only when something happens (a click, a voice command, a re-ID result). Act on it when `mailbox_read_latest()` returns `true`. Because only the newest value is kept, two events very close together can merge into one; that is fine for these three.

## The interfaces

| Header | From → To | Kind | Fake rate |
|---|---|---|---|
| `vision_to_behaviour.h` | Vision → Behaviour | state | 30 Hz |
| `behaviour_to_balance.h` | Behaviour → Balance | state | 50 Hz |
| `balance_to_behaviour.h` | Balance → Behaviour | state | 100 Hz |
| `vision_to_web.h` | Vision → Web | state | 30 Hz |
| `web_to_vision.h` | Web → Vision | event | click every 4 s |
| `vision_to_reid.h` | Vision → Re-ID | state | 30 Hz |
| `reid_to_vision.h` | Re-ID → Vision | event | 1 per second |
| `web_to_behaviour.h` | Web → Behaviour | state | 2 Hz |
| `voice_to_behaviour.h` | Voice → Behaviour | event | every 5 s |
| `controller_to_behaviour.h` | BT controller → Behaviour | state | 50 Hz |

### `vision_to_behaviour_t` (Vision → Behaviour)

Where the locked target is and how far away.

| Field | Meaning |
|---|---|
| `frame` | camera frame number |
| `target_id` | locked target's ID, or `PERSON_ID_NONE` |
| `target_detected` | target visible in this frame (`false` = lost) |
| `offset_x` | centre of the target's box: -1 left edge, 0 centre, +1 right edge |
| `offset_y` | -1 bottom edge, 0 centre, +1 top edge. Positive means the target is above centre, so pitch the camera **up**. Note this is the opposite direction from image y. |
| `distance_m` | estimated distance (m) |

The offsets and distance only mean something when `target_detected` is true. Behaviour keeps its own history of past positions for the last-known-path search.

### `behaviour_to_balance_t` (Behaviour → Balance)

| Field | Meaning |
|---|---|
| `timestamp_ns` | when the command was made |
| `forward_speed_mps` | + forward |
| `turn_rate_dps` | + turn left (counter-clockwise from above) |
| `camera_pitch_deg` | camera angle **relative to the ground**, + up. Balance subtracts the body tilt so the view stays steady. |
| `enable` | `false` = motors off. To stop but keep balancing, send `enable = true` with zero speed. |

Balance should treat a stale command (old `timestamp_ns`) as `enable = false`.

### `balance_to_behaviour_t` (Balance → Behaviour)

| Field | Meaning |
|---|---|
| `timestamp_ns` | when measured |
| `tilt_deg` | body tilt from vertical, + leaning forward |
| `left_wheel_mps`, `right_wheel_mps` | wheel ground speeds, + forward |
| `fallen` | tilted past recovery; Balance has cut the motors |

### `vision_to_web_t` (Vision → Web)

`frame`, `target_id`, and `count` boxes in `boxes[]`. Each `person_box_t` is `id, x, y, w, h` with `(x, y)` the top-left corner, all normalised 0–1.

### `web_to_vision_t` (Web → Vision)

The user clicked a person: `frame` is the frame number the browser was **showing** at the time, and `person_id` is the ID of the box they clicked. The stream lags the camera, so **Web** does the matching: it keeps the last second or two of `vision_to_web_t` boxes and checks the click against the boxes of the frame on screen, not the newest one. Clicks on empty space are dropped and never published. Vision makes `person_id` the target, or ignores it if that person has gone.

### `vision_to_reid_t` (Vision → Re-ID)

`frame`, `target_id`, and `count` entries in `people[]`, each a box plus an `image_crop_t`:

| Field | Meaning |
|---|---|
| `pixels` | RGB888 (3 bytes/pixel, R first), row by row; `NULL` = no crop |
| `width`, `height` | in pixels (longest side at most 128) |
| `stride` | bytes from one row to the next (≥ `width * 3`) |

**What the crop shows:** while people are found by the AprilTag on their chest, `box` is the tag's box (the same one Web and Behaviour get), but the crop is the person's **torso**: 2.5 tag widths wide, centred on the tag, from the tag's top edge down to 3 tag heights below its bottom edge, cut off at the image edges. Every tag looks the same to a colour histogram; the clothes don't. The tag is in the top part of the crop. Colours are not white-balanced (they lean green, the same for everyone).

**Who owns the crop memory:** Vision does. The mailbox copies the pointer, not the pixels. Vision keeps crops in a ring of `VISION_REID_CROP_LIFETIME_FRAMES` (8) frames, so frame N's pixels stay valid until Vision publishes frame N + 8. Re-ID must copy what it needs (or finish with it) before then, and must never free or write to the pixels. The fake keeps its crops for the whole run.

### `reid_to_vision_t` (Re-ID → Vision)

One comparison result: `frame`, `person_id` (the detection compared), `target_id` (whose signature it was compared against), `confidence` 0–1, and `is_match` (passed Re-ID's threshold). If `is_match`, Vision gives `person_id` the target's ID, but only while the target is missing (its track is gone) and only for a `frame` at most 4 frames old. (While people wear tags, Vision also recognises a returning target by its tag's code by itself; Re-ID matters when the code can't tell, e.g. two people with the same tag.)

### `web_to_behaviour_t` (Web → Behaviour)

`mode` (`WEB_MODE_STOP` = 0, `WEB_MODE_FOLLOW`, `WEB_MODE_MANUAL`), `set_distance_m` (following distance), `person_height_m` (for the distance estimate). Published regularly so it doubles as a "webpage still connected" heartbeat.

### `voice_to_behaviour_t` (Voice → Behaviour)

`command` (`VOICE_CMD_NONE` = 0, `FOLLOW`, `STAY`, `STOP`) and `confidence` 0–1. Behaviour decides what to accept: `STOP` always, `FOLLOW` and `STAY` only at confidence 0.5 or more (`VOICE_MIN_CONFIDENCE`), and nothing heard more than 2 s ago. "stop" and "stay" latch a stop (balance in place); "follow me" clears it.

### `controller_to_behaviour_t` (BT controller → Behaviour)

| Field | Meaning |
|---|---|
| `timestamp_ns` | time it was published (every 20 ms) |
| `connected` | controller paired and connected (false: sticks and buttons are zero) |
| `left_x`, `left_y`, `right_x`, `right_y` | sticks -1..1; x + right, y + **forward/up** |
| `buttons` | `CTRL_BTN_*` bitmask, 1 = pressed |

Published at a fixed 50 Hz with the latest state even when nothing changes (a held stick sends no input events), and also while no controller is connected (`connected` = false), so it doubles as a heartbeat. The controller always overrides following: moving the left stick takes over in any webpage mode, until 1 s after it is let go. In webpage mode Manual, Behaviour stops the robot (balances in place) if `connected` is false or the controller goes silent; during an override, a disconnect just ends the override. The controller code lives in `src/behaviour/controller.c`; see [src/behaviour/README.md](../src/behaviour/README.md).

## Browser ↔ robot messages (owner: Joban)

One WebSocket (`/ws`, protocol `robot-protocol`) on port 8080. The robot pushes `boxes`, `status` and camera frames; the browser sends `auth`, `settings` (also every 500 ms as the heartbeat, once unlocked) and `click`.

**Who may control the robot:** anyone can connect and watch, and anyone can send `STOP`. The browser must send the control token with `auth` before the robot obeys `settings` (other than STOP) or `click`, and only an unlocked browser counts for the heartbeat and for the "stop when the last controlling browser leaves" rule. See [building.md](building.md#webpage-security).

```json
{ "type": "boxes", "frame": 1234, "target_id": 1,
  "boxes": [ { "id": 1, "x": 0.41, "y": 0.12, "w": 0.18, "h": 0.70 } ] }

{ "type": "status", "mode": "FOLLOW", "set_distance_m": 1.5, "person_height_m": 1.7,
  "target_id": 1, "vision": true, "video": true, "clients": 1 }

{ "type": "auth", "token": "<the control token>" }      browser -> robot
{ "type": "auth", "ok": true }                          robot -> browser (false = refused)

{ "type": "click", "frame": 1228, "x": 0.52, "y": 0.44 }

{ "type": "settings", "mode": "FOLLOW", "set_distance_m": 1.5, "person_height_m": 1.7 }
```

- `boxes` is a copy of `vision_to_web_t`. Web reads Vision's newest message up to 30 times a second and sends it on, so a browser sees at most 30 `boxes` messages a second (a slow browser only gets the newest).
- `status` only contains values Web really has: the mode and settings it holds, `target_id` and `vision` from `vision_to_web_t`, `video` (camera frames are arriving), and `clients` (open browsers). `vision` is true only while boxes keep arriving (the last one is under 1 s old); when Vision goes quiet it turns false, `target_id` becomes -1, and the page hides the old boxes. It is sent when something changes. There is no `tilt_deg`, `distance_m` or `battery_v`: Web has no interface for them yet (see below).
- `auth`: the robot answers `{"type":"auth","ok":true|false}`. Five wrong tokens on one connection close it; ten in a row from anywhere disable unlocking for 30 s. The token is never logged. At most 8 browsers can be connected at once.
- `settings` from a browser that has not unlocked control is ignored, except `"mode": "STOP"`, which is always obeyed (its other fields are ignored).
- `click`: `frame` is the Vision frame number of the picture the user was looking at. Web checks the click against that frame's boxes (it keeps the last 64 messages, about 2 s at 30 per second), accepting a stored frame up to 3 frame numbers away. A hit becomes a `web_to_vision_t`; a miss, a malformed click, or a click while Vision is silent, is dropped and nothing is published. The page highlights the clicked person as "selecting" until `target_id` confirms it.
- **Camera frames** are WebSocket *binary* messages: 4 bytes (big-endian) with the Vision frame number of the picture, then one complete JPEG (640x360). A slow browser gets only the newest frame. The page picks the boxes with that number (±3) and sends it as the click's `frame`.

### Camera picture (Vision → Web)

Vision owns the camera. Web gets its pictures through a function, not a mailbox (a frame is 691,200 bytes): `main.c` sets `web_io_t.get_frame = vision_copy_latest_frame` (see `src/vision/README.md`, "Frames for the video stream"). Web's video thread calls it about 15 times a second and, while at least one browser is connected, JPEG-encodes each new frame at quality 70 (`stb_image_write`, vendored in `third_party/stb`, so nothing has to be installed on the board) and tags it with Vision's frame number. That number is exact, so a click always names the picture the user saw. The picture for frame N is ready before Vision publishes the boxes for N, so the page may draw the boxes of N-1 over picture N for a moment until they arrive. The status's `video` is true while Vision gave a new frame number in the last 1.5 s (watched or not); if Vision stops or hangs it turns false.

**Fallback, GStreamer:** with `get_frame` NULL, or `WEB_VIDEO_SOURCE=tcp`, Web instead reads an MJPEG stream from a GStreamer pipeline ending in `multipartmux ! tcpserversink` (the test pipeline in the README), by default `127.0.0.1:5000` (`WEB_STREAM_HOST` / `WEB_STREAM_PORT` override it). It reconnects by itself if the pipeline restarts, and JPEGs larger than 512 KB are dropped. That stream carries no frame number, so those pictures are tagged with the newest Vision frame Web had when they arrived (approximate). It can't be used while Vision has the camera open.

### Open items

- **Status values Web can't see yet.** Showing tilt, measured distance or battery needs more mailboxes into Web (`balance_to_behaviour_t`, `vision_to_behaviour_t`) or new interfaces. Battery has no source at all. Not added until the team agrees it is needed.

## Fake data

`fake/fake.h` has a generator per interface plus `fake_start(iface, &mailbox)` to publish it from a background thread. All the fake vision data comes from one imaginary scene (`fake/fake_scene.h`) with three people, so boxes, distances, clicks and crops agree. The interesting cases happen on a schedule:

- target lost for 2 s every 15 s
- a click on someone every 4 s (skipped when the chosen person is out of view)
- voice command every 5 s (FOLLOW, STAY, FOLLOW, STOP)
- web mode: FOLLOW 20 s, MANUAL 5 s, STOP 5 s
- controller silent for 2 s then disconnected for 1 s, every 20 s
- robot "falls" for 2 s every 60 s
