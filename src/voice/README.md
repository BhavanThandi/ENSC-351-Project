# Voice commands

Voice captures 48 kHz, signed 16-bit mono samples from the USB adapter with
ALSA. FFmpeg applies an 80 Hz high-pass filter and resamples to 16 kHz.
PocketSphinx listens for `follow me`, `stay`, and `stop`. Voice publishes the
detected command, score, and monotonic timestamp to the existing
`voice_to_behaviour` mailbox. If one utterance contains multiple detections,
Voice chooses STOP when present and otherwise uses the last detected command.
The Behaviour module owns the decision to act on a message.

## Test on the BeagleY-AI

The runtime packages are `alsa-utils`, `ffmpeg`, `pocketsphinx`, and
`pocketsphinx-en-us`. Stop any standalone recording or keyword pipeline before
testing. Run `arecord -l` to find the USB adapter, and use its card *name*
rather than its number, because the number can change after a reboot. The
wired C-Media mic shows up as card `Device`, so its device is
`plughw:CARD=Device,DEV=0` (Debian 13 ships PocketSphinx 0.8+5prealpha, which
still has `pocketsphinx_continuous`).

From the project root on the board:

```sh
gcc -std=c11 -Wall -Wextra -Werror -D_POSIX_C_SOURCE=200809L \
  -Iinclude -Isrc src/voice/tools/voice_demo.c src/voice/voice.c \
  src/common/mailbox.c src/common/module_thread.c src/common/time_util.c \
  -pthread -o voice_demo
./voice_demo plughw:CARD=Device,DEV=0
```

The CMake build also provides the `voice_demo` target. The demo runs the
voice module and reads its mailbox without starting the other robot modules.
Say one phrase at a time, with a short pause afterwards. The expected output
is a `voice_to_behaviour` event with `FOLLOW`, `STAY`, or `STOP`, a sequence
number, and the PocketSphinx score. Check for false triggers with a few
unrelated phrases. Press Ctrl+C to exit. The `Broken pipe` messages from
FFmpeg at exit are harmless. Decoder diagnostics are saved to
`$HOME/kws_board.log`; the systemd service has no `HOME`, so there it is
`/kws_board.log`.

The full robot program enables live capture when started with, for example,
`ROBOT_VOICE_DEVICE=plughw:CARD=Device,DEV=0 ./robot`.

## Bench results (2026-11-29)

Details are in `docs/ms2/voice_bench.txt`.

- With the mic close to the mouth, every word was spotted: stop, stay and
  follow me each 10/10. With the motors running, stop was 9/10. There were
  no false "follow me" detections, and motor noise did not matter.
- At about 1 m, "stop" was not heard at all, and no threshold fixes that
  without many false stops. The mic therefore has to be worn by the person.
- Retest 2026-12-01 with the worn wireless mic (USB receiver, also card
  `Device`) at 2-3 m: stop 10/10, stay 10/10. `follow me` needed `/1e-15/`
  to catch 10/10 (it got 6/10 at `/1e-5/`), with no false "follow me" in
  normal talk. `follow me` is now `/1e-15/` (it was `/1e-20/` at first, which
  fired about 5 times a minute with the distant wired mic). `stay` and `stop`
  stay at `/1e-10/`.
- The confidence is 0.82 to 0.94 for real and false detections alike, so
  Behaviour's 0.5 minimum never filters anything.
- An event arrives about 1.5 s after the word. Voice uses about 20% of one
  core.
