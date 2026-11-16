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
testing. Run `arecord -l` and use the USB adapter's card and device numbers
in the command below. On the board tested with the standalone pipeline, they
were `1,0`.

From the project root on the board:

```sh
gcc -std=c11 -Wall -Wextra -Werror -D_POSIX_C_SOURCE=200809L \
  -Iinclude -Isrc src/voice/tools/voice_demo.c src/voice/voice.c \
  src/common/mailbox.c src/common/module_thread.c src/common/time_util.c \
  -pthread -o voice_demo
./voice_demo hw:1,0
```

The CMake build also provides the `voice_demo` target. The demo runs the
voice module and reads its mailbox without starting the other robot modules.
Say one phrase at a time, with a short pause afterwards. The expected output
is a `voice_to_behaviour` event with `FOLLOW`, `STAY`, or `STOP`, a sequence
number, and the PocketSphinx score. Check for false triggers with a few
unrelated phrases. Press Ctrl+C to exit. Decoder diagnostics are saved to
`~/kws_board.log`.

The full robot program enables live capture when started with, for example,
`ROBOT_VOICE_DEVICE=hw:1,0 ./robot`. Use the device reported by `arecord -l`.
The thresholds for `stay` and `stop` are initial settings and need testing on
the board with your microphone and background noise.
