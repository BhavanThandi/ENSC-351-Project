# Vision

Owner: Ishaan. Finds the person to follow in the camera image and tells the other modules where they are.

Right now the target is a **printed AprilTag** worn by the person to follow. TI person detection is not available yet (see "Not done yet"); everything after the detector stays the same when it is added.

## What it does

Once per camera frame (about 9 per second on the board):

1. Grab a raw 1920x1080 frame from the camera (`frame_source`).
2. Turn it into a grey image (`bayer`).
3. Find AprilTags in it (`marker`).
4. Give each box an ID that stays the same from frame to frame (`tracker`, matching boxes by overlap).
5. Pick the target: the first tag seen (the biggest if several), or the one clicked in the browser. If the target was out of sight and a new box shows up with the target's tag code, it is the target back and gets the target's ID. If Re-ID says a person is the target again, they get the target's ID back too.
6. Work out where the target is: sideways offset, up/down offset and distance (`geometry`).
7. Cut a small RGB picture of each person's torso (below their tag) for Re-ID (`crops`).
8. Publish: `vision_to_behaviour` (target position and distance), `vision_to_web` (all boxes), `vision_to_reid` (all boxes and crops).

If the target is out of sight for 45 frames (a few seconds) it is dropped and the next tag seen becomes the target.

## Files

| File | What it is |
|---|---|
| `vision.c` | The module: thread, target choice, publishing |
| `frame_source.c` | Camera capture (V4L2), or playback of a raw recording |
| `bayer.c` | Raw sensor frame to grey image |
| `marker.c` | AprilTag detection, boxes in 0..1 image coordinates, tag side length |
| `tracker.c` | Stable IDs by box overlap (IoU) |
| `geometry.c` | Offsets, distance, distance smoothing |
| `crops.c` | RGB torso crops for Re-ID, kept in a ring of buffers |
| `tools/marker_check.c` | Run the detector on a recording; calibrate the focal length |
| `tools/vision_demo.c` | Run Vision on its own and print what Behaviour receives |
| `tools/make_test_clip.c` | Make a synthetic recording with tags in it (no camera needed) |
| `tools/test_clip.c` | Draws the synthetic frames; also used by `tests/test_vision_e2e.c` |
| `tools/build_arm.sh` | Build the two tools for the BeagleY-AI without the Web libraries |

The AprilTag library is in `third_party/apriltag` (BSD 2-Clause, University of Michigan / AprilRobotics; its license is in that folder). Only the `tag36h11` family is built.

## The tag

- Family **tag36h11**. **Give every person a different tag ID** (0, 1, 2, ...). Vision uses the ID to recognise the target when it comes back into view, so two people with the same ID can be mixed up: whenever the target is not detected (even for one frame) and the other person shows up as a new box, Vision can give them the target's ID, and from then on the robot follows the wrong person.
- Easiest: print [docs/tags/tag36h11_ids_0-5.pdf](../../docs/tags/tag36h11_ids_0-5.pdf) at **100 % / Actual size** (one tag per Letter page, IDs 0-5, already the right size and margin, with a cut line). For other IDs: `build/make_tag_pdf tags.pdf 6 7 8` (it checks each tag with the detector first).
- Or print `tag36_11_00000.png` (ID 0; `..._00001.png` is ID 1, and so on) from <https://github.com/AprilRobotics/apriltag-imgs> (folder `tag36h11`), enlarged **without smoothing** so the squares stay sharp.
- The black square must be **12.7 cm (5 in)** wide. `MARKER_TAG_SIZE_M` in `marker.h` is that size; if you print a different size, change it and recalibrate.
- Stick it flat on stiff card, facing the camera, and wear it on the chest (Re-ID's crop is the torso below it). Leave **at least 1.6 cm of extra white** around the tag's own white border (one more cell of the tag's grid; the synthetic clips have this). A print trimmed right at the tag's border is harder to find, worst at 3 m.

## Running on the board

On the host, from the repo folder:

```sh
bash src/vision/tools/build_arm.sh
scp build-vision-arm/vision_demo build-vision-arm/marker_check <user>@192.168.7.2:~/
```

On the board:

```sh
sudo sh deploy/camera_setup.sh   # every boot; creates /dev/video-imx219-cam0
# (beagle-camera-setup alone isn't enough on the 7.2 kernel: streaming fails with
#  "Broken pipe" until the ticsi2rx block's format is set too, which this script does)
./vision_demo 30           # runs 30 s and prints the target
```

Output looks like `frame 94  target 1  offset_x -0.00  offset_y -0.26  distance 2.04 m`. `offset_x` is -1 (left) to +1 (right), `offset_y` is -1 (bottom) to +1 (top), distance is in metres. `NOT SEEN` means the target is not in view.

Vision sets the sensor's exposure (800) and analogue gain (225) itself, because they reset to dark values after every camera setup.

### Without a camera

- **A PC, or the board before `beagle-camera-setup`:** `robot` still starts; Vision prints a warning and publishes "no target" at 15 Hz. It looks for the camera every 2 s and starts working when it appears.
- **The camera fails while running:** Vision logs it once, closes the camera and does the same (no target at 15 Hz, retry every 2 s). If the camera is only late (no frame for 200 ms), Vision publishes "not seen" for the last frame number until frames come back. Either way it never goes silent, and `vision_copy_latest_frame()` returns 0 while there is no camera.
- **Play a recording instead:** `VISION_RAW_FILE=clip.raw ./build/vision_demo 10`. A recording is raw 8-bit RGGB 1920x1080 frames, made on the board with
  `v4l2-ctl -d /dev/video-imx219-cam0 --set-fmt-video=width=1920,height=1080,pixelformat=RGGB --stream-mmap --stream-count=150 --stream-to=/tmp/clip.raw`.
  A `VISION_RAW_FILE` that can't be opened is an error.
- **Play it faster:** `VISION_RAW_FPS=0` plays a recording as fast as Vision can process it (the default is the camera's 15 per second). The tests use this.

### Synthetic recordings

`make_test_clip` draws raw frames of a grey wall with people in coloured shirts wearing tag36h11 tags, at a chosen distance, place and angle, so Vision can be tried without a camera or a real recording:

```sh
./build/make_test_clip still /tmp/still.raw 2.0 -0.3 0.2 45   # tag at 2.0 m, left, up, turned 45 degrees
./build/make_test_clip approach /tmp/approach.raw              # a scripted clip
VISION_RAW_FILE=/tmp/approach.raw ./build/vision_demo 10
./build/marker_check /tmp/still.raw 2.0 4                      # what the detector sees
```

`still` takes `<out.raw> <distance_m> [x] [y] [angle_deg] [frames] [tag_id]`; `x` and `y` are -1..1 like `offset_x` and `offset_y`. The scripts (`approach`, `sweep`, `hide`, `rotate`, `two`) are described in `tools/test_clip.h`. Each frame is 2 MB, so write clips to `/tmp`, not the repo. The tag is drawn exactly `FOCAL_PX` x 0.127 m / distance pixels wide, so the clips check Vision's arithmetic, not the camera: they have no blur, glare or bad exposure.

`tests/test_vision_e2e.c` runs the real Vision module on these clips and checks what Behaviour, Web and Re-ID receive: nothing while no tag is there, one stable ID, distance at 1.0 / 2.0 / 3.0 / 1.5 m, offsets while moving, keeping the target through hides and fast moves, a turned tag, a click, a Re-ID match, and the crops.

## Frames for the video stream

Vision owns the camera, so Web gets its pictures from Vision. From any thread in `robot`:

```c
uint8_t rgb[VISION_STREAM_BYTES];                 /* 640 x 360 x 3 */
uint32_t frame = vision_copy_latest_frame(rgb);   /* 0 = no frame yet */
```

`rgb` is RGB888, R first, row by row, no padding, not white-balanced (it leans green). `frame` is numbered like `vision_to_web_t.frame`, and the picture for frame N is available before the boxes for frame N are published. Boxes are 0..1, so they scale to any picture size.

`main.c` passes this function to Web as `web_io_t.get_frame`. Web calls it about 15 times a second from its own video thread, JPEG-encodes each new frame and sends it to the page tagged with this frame number (see `src/web/vision_video.h`).

## Distance

Distance = `FOCAL_PX` x tag size / tag side in pixels. The side is measured along the tag's edges (from its four corners), not from its upright box, so a tag turned in the image reads the same distance. If the tag is turned away from the camera about one axis (the person turning, or the tag tilted back), the longer pair of opposite edges keeps its length and is used. Turned about both axes, both pairs are shorter and the distance reads too far, by about 1 / cos of the smaller angle (4% at 15 degrees, 15% at 30). The result is smoothed (`DISTANCE_ALPHA` 0.3 in `vision.c`): after a quick move it takes about 9 frames (1 s on the board) to get within 5% of the new distance. A target that was out of sight for more than 3 frames starts with a fresh, unsmoothed distance.

On synthetic clips Vision reads 1.0, 2.0 and 3.0 m to within 0.3% (also for a tag turned 45 degrees). On the real camera it read 2.05 m at a tape-measured 2.0 m (with the old box-height measure).

### Calibrating

`FOCAL_PX` (in `frame_source.h`) is **1520**, measured with a tape measure at 2.0 m, back when distance used the tag's box height. For an upright tag facing the camera the side length is the same, but **re-check it** with `marker_check` (below, now using the side length) at 2.0 m. To redo it: record a clip with the tag still at a measured distance, then

```sh
./marker_check clip.raw 2.0 4
```

The last line gives the focal length in pixels. Put it in `FOCAL_PX`. The third argument is the detector's `quad_decimate` (see below).

## Crops for Re-ID

Each person's crop is their torso, not the tag (all tags look the same to a colour histogram): 2.5 tag widths wide, centred on the tag, from the tag's top edge down to 3 tag heights below its bottom edge, cut off at the image edges, and shrunk so the longest side is at most 128 pixels. The box sent with it is still the tag's box. See `vision_to_reid.h` for how long the pixels stay valid.

## Speed

`MARKER_DECIMATE` in `vision.c` sets how coarse the detector's image is. On the board: 2.0 takes about 264 ms per frame, **4.0 takes about 83 ms** and finds the tag as often at 3 m. 4.0 is used.

## Not done yet

- **Person detection** (TI Edge AI) is blocked: the board runs the plain BeagleBoard Debian image, which has no TI software.
- **Crops are not white-balanced** (they look green). The torso region assumes the tag is worn on the chest; a tag held in the hand gives a crop of whatever is below it.
- **Tested only on synthetic clips** since these changes: the distance from the tag's edges, the torso crops and finding the target again by its tag code need a check with the real camera (blur when walking, exposure, a real print).
- **Two people with the same tag ID** can be mixed up (see "The tag"), and Vision then stays on the wrong person. Give every person a different tag ID.
