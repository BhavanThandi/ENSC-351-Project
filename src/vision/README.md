# Vision

Owner: Ishaan. Finds the person to follow in the camera image and tells the other modules where they are.

Right now the target is a **printed AprilTag** worn by the person to follow. TI person detection is not available yet (see "Not done yet"); everything after the detector stays the same when it is added.

## What it does

Once per camera frame (about 9 per second on the board):

1. Grab a raw 1920x1080 frame from the camera (`frame_source`).
2. Turn it into a grey image (`bayer`).
3. Find AprilTags in it (`marker`).
4. Give each box an ID that stays the same from frame to frame (`tracker`, matching boxes by overlap).
5. Pick the target: the first tag seen (the biggest if several), or the one clicked in the browser. If Re-ID says a person is the target again, they get the target's ID back.
6. Work out where the target is: sideways offset, up/down offset and distance (`geometry`).
7. Cut a small RGB picture out of each box for Re-ID (`crops`).
8. Publish: `vision_to_behaviour` (target position and distance), `vision_to_web` (all boxes), `vision_to_reid` (all boxes and crops).

If the target is out of sight for 45 frames (a few seconds) it is dropped and the next tag seen becomes the target.

## Files

| File | What it is |
|---|---|
| `vision.c` | The module: thread, target choice, publishing |
| `frame_source.c` | Camera capture (V4L2), or playback of a raw recording |
| `bayer.c` | Raw sensor frame to grey image |
| `marker.c` | AprilTag detection, boxes in 0..1 image coordinates |
| `tracker.c` | Stable IDs by box overlap (IoU) |
| `geometry.c` | Offsets, distance, distance smoothing |
| `crops.c` | RGB crops for Re-ID, kept in a ring of buffers |
| `tools/marker_check.c` | Run the detector on a recording; calibrate the focal length |
| `tools/vision_demo.c` | Run Vision on its own and print what Behaviour receives |
| `tools/build_arm.sh` | Build the two tools for the BeagleY-AI without the Web libraries |

The AprilTag library is in `third_party/apriltag` (BSD 2-Clause, University of Michigan / AprilRobotics; its license is in that folder). Only the `tag36h11` family is built.

## The tag

- Family **tag36h11**, any ID (we use 0).
- Print `tag36_11_00000.png` from <https://github.com/AprilRobotics/apriltag-imgs> (folder `tag36h11`), enlarged **without smoothing** so the squares stay sharp.
- The black square must be **12.7 cm (5 in)** wide. `MARKER_TAG_SIZE_M` in `marker.h` is that size; if you print a different size, change it and recalibrate.
- Stick it flat on stiff card, facing the camera, with a white border around it.

## Running on the board

On the host, from the repo folder:

```sh
bash src/vision/tools/build_arm.sh
scp build-vision-arm/vision_demo build-vision-arm/marker_check <user>@192.168.7.2:~/
```

On the board:

```sh
sudo beagle-camera-setup   # every boot; creates /dev/video-imx219-cam0
./vision_demo 30           # runs 30 s and prints the target
```

Output looks like `frame 94  target 1  offset_x -0.00  offset_y -0.26  distance 2.04 m`. `offset_x` is -1 (left) to +1 (right), `offset_y` is -1 (bottom) to +1 (top), distance is in metres. `NOT SEEN` means the target is not in view.

Vision sets the sensor's exposure (800) and analogue gain (225) itself, because they reset to dark values after every camera setup.

### Without a camera

- **A PC, or the board before `beagle-camera-setup`:** `robot` still starts; Vision prints a warning and publishes "no target" at 15 Hz.
- **Play a recording instead:** `VISION_RAW_FILE=clip.raw ./build/vision_demo 10`. A recording is raw 8-bit RGGB 1920x1080 frames, made on the board with
  `v4l2-ctl -d /dev/video-imx219-cam0 --set-fmt-video=width=1920,height=1080,pixelformat=RGGB --stream-mmap --stream-count=150 --stream-to=/tmp/clip.raw`.
  A `VISION_RAW_FILE` that can't be opened is an error.

## Frames for the video stream

Vision owns the camera, so Web gets its pictures from Vision. From any thread in `robot`:

```c
uint8_t rgb[VISION_STREAM_BYTES];                 /* 640 x 360 x 3 */
uint32_t frame = vision_copy_latest_frame(rgb);   /* 0 = no frame yet */
```

`rgb` is RGB888, R first, row by row, no padding, not white-balanced (it leans green). `frame` is numbered like `vision_to_web_t.frame`, and the picture for frame N is available before the boxes for frame N are published. Boxes are 0..1, so they scale to any picture size.

`main.c` passes this function to Web as `web_io_t.get_frame`. Web calls it about 15 times a second from its own video thread, JPEG-encodes each new frame and sends it to the page tagged with this frame number (see `src/web/vision_video.h`).

## Calibrating the distance

Distance = `FOCAL_PX` x tag size / tag height in pixels. `FOCAL_PX` (in `vision.c`) is **1520**, measured with a tape measure at 2.0 m (Vision then read 2.05 m).

To redo it: record a clip with the tag still at a measured distance, then

```sh
./marker_check clip.raw 2.0 4
```

The last line gives the focal length in pixels. Put it in `FOCAL_PX`. The third argument is the detector's `quad_decimate` (see below).

## Speed

`MARKER_DECIMATE` in `vision.c` sets how coarse the detector's image is. On the board: 2.0 takes about 264 ms per frame, **4.0 takes about 83 ms** and finds the tag as often at 3 m. 4.0 is used.

## Not done yet

- **Person detection** (TI Edge AI) is blocked: the board runs the plain BeagleBoard Debian image, which has no TI software.
- **Crops are of the tag, not the person**, so Re-ID has nothing to compare until person detection exists. The crops are not white-balanced (they look green).
- **Distance uses the tag's upright box height**, so a tag tilted 45 degrees reads about 30% too close. Using the tag's edge length would fix it.
- **Re-acquiring a lost target:** a tag hidden for 1 to 3 seconds comes back with a new ID. Re-ID is expected to bridge the gap.
