# Vision and Re-ID camera test

`vision_process_frame()` takes an RGB888 frame and the detector's normalized
boxes, publishes RGB crops on `vision_to_reid`, and consumes
`reid_to_vision` to reassign the selected target to a visible, recent match.
The target stays selected during temporary loss. Only a fresh match for the
current target can reacquire it.

Call this function once per frame from the Vision producer, or drive it from
a standalone program after `vision_init()`. The current robot Vision worker
still needs an automatic detector to provide frames and boxes. The demo below
provides fixed boxes to test the round trip independently with the motors off.

Vision owns its crop ring and holds the `vision_to_reid` mailbox lock while
writing any crop slot. Re-ID holds that same lock while computing histograms
from the current frame. Anyone replacing the crop producer should follow
this locking rule.

## Build on the BeagleY-AI

From the project root:

```sh
gcc -std=c11 -Wall -Wextra -Werror -D_POSIX_C_SOURCE=200809L \
  -Iinclude -Isrc src/vision/tools/vision_reid_demo.c \
  src/vision/vision.c src/reid/reid.c src/common/mailbox.c \
  src/common/module_thread.c src/common/time_util.c -pthread -lm \
  -o /tmp/vision_reid_demo
```

## Test with a USB webcam

On the board, use `v4l2-ctl --list-devices` or `ls /dev/v4l/by-id/` to
identify the USB webcam capture node. The commands below use `/dev/video0`
as an example. Replace it if your camera uses another node.

Save a preview with the exact two boxes used by the test:

```sh
ffmpeg -hide_banner -loglevel error -nostdin -y -f v4l2 -i /dev/video0 \
  -frames:v 1 -vf 'scale=320:240,drawbox=x=32:y=48:w=96:h=144:c=lime:t=2,drawbox=x=192:y=48:w=96:h=144:c=yellow:t=2' \
  -update 1 /tmp/reid_camera_preview.png
```

Aim the camera so two people wearing different colours can fill the boxes
with their clothing. Start with the target in the left box and the
distractor in the right box. Keep the camera and distractor still.

```sh
ffmpeg -hide_banner -loglevel error -nostdin -f v4l2 -i /dev/video0 \
  -an -vf 'fps=10,scale=320:240' -pix_fmt rgb24 -f rawvideo - |
/tmp/vision_reid_demo 8
```

Each phase lasts eight seconds. On LEARN, both people are in position.
On LOST, the target steps out of the left box. On RETURN, the same target
steps back into the left box. The test harness assigns that person ID 42
on return. Look for a distractor rejection, target reacquisition, and
`PASS: Vision/Re-ID round trip`. FFmpeg can report a broken pipe at the end
when the demo has finished reading.

The demo reads tightly packed 320×240 RGB888 frames at 10 FPS from stdin.
For an IMX219 ribbon camera, first verify the BeagleY-AI's CSI capture
pipeline. Its output needs to be converted to this same RGB format before
using the demo.

## Test from a recorded clip

Record a 24-second clip using the same framing. Keep both people in their
boxes at the start, have the target step away at eight seconds, and return
at 16 seconds. With FFmpeg on the board:

```sh
ffmpeg -hide_banner -loglevel error -nostdin -i camera_test.mp4 \
  -an -vf 'fps=10,scale=320:240' -pix_fmt rgb24 -f rawvideo - |
/tmp/vision_reid_demo 8
```
