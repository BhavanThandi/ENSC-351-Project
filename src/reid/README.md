# Colour-histogram Re-ID

Vision supplies RGB888 crops through `vision_to_reid`. The worker learns
two normalized colour histograms from the selected person, one for each half
of the crop. The HSV bins and Bhattacharyya similarity come from the
standalone tracker. The worker updates the reference from similar crops of
the selected ID and resets it when the selection changes or clears.

When the selected ID is absent, the worker compares the visible crops with
the saved reference. It publishes the best candidate through
`reid_to_vision` with the original target ID, candidate ID, frame, score,
and match flag. The initial acceptance settings are a score of at least
0.72 and a lead of at least 0.08 over the next candidate, if present.
The score measures appearance similarity. Similar clothing and lighting
changes can make colour-only identification unreliable.

The integration expects Vision to keep the target ID selected during
temporary loss and to honor the crop-buffer lifetime in `vision_to_reid.h`.
Re-ID computes the histograms during frame processing and retains only the
signature. It checks whether fresher input has overtaken the crop before
using its result. The uploaded Vision stub publishes empty frames, so live
camera testing requires the real Vision crop producer and match consumer.

## Run the mailbox test

From the project root on Debian or the BeagleY-AI:

```sh
gcc -std=c11 -Wall -Wextra -Werror -D_POSIX_C_SOURCE=200809L \
  -Iinclude -Isrc -Ifake tests/test_reid.c src/reid/reid.c \
  src/common/mailbox.c src/common/module_thread.c src/common/time_util.c \
  fake/fake_vision.c fake/fake_scene.c -pthread -lm -o /tmp/test_reid
/tmp/test_reid
```

The test learns a target from the fake Vision generator, rejects a
distractor, and recovers the target under ID 42. It also tests an ambiguous
match and clearing the selected target. The test ends with
`PASS: Re-ID mailbox test`. The normal project build already compiles the
worker through the `robot_reid` CMake target.
