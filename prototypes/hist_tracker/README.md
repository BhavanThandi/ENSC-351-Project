# BeagleY-AI C Colour-Histogram Tracker

This project ports the **recorded-video colour histogram tracker to BeagleY-AI** (TI AM67A, 64-bit Arm Linux). **Tracking is written in ISO C11** (`hist_tracker.c`). FFmpeg handles decoding/resizing and MP4 encoding; there is **no Python and no C++**.

Run it headlessly over SSH (no desktop/monitor required). The default processing size is **320x240 at 12 FPS** to reduce ARM CPU use. The video aspect ratio is preserved with black letterboxing.

## 1. Transfer files from your laptop

- From the repository root or the directory where you extracted the ZIP, copy `prototypes/hist_tracker` to the board. You can also open the folder directly on the board if it is on a mounted NFS share.
- From your laptop or Debian VM, replace `USER@BOARD_IP` with the username and IP you use to SSH into your board:

  ```sh
  scp -r prototypes/hist_tracker USER@BOARD_IP:~/
  ```

- Then SSH to your BeagleY-AI and enter the folder:

  ```sh
  ssh USER@BOARD_IP
  cd ~/hist_tracker
  ```

If your clip is not in this folder yet, copy it over too, or refer to its absolute path when running the scripts.

## 2. Install dependencies **on the BeagleY-AI** (one time)

```sh
uname -m                        # should say aarch64
sudo apt update
sudo apt install -y build-essential ffmpeg
make                             # builds ARM64 ./hist_tracker natively
file hist_tracker                # if 'file' exists, should show ARM aarch64 executable
```

Your board needs enough free space for the input/output video and working FFmpeg processes. If `apt` fails, first check networking and that the system date/time are correct. `file` is optional; if missing, `sudo apt install file`.

**Important:** Do NOT copy an already compiled x86_64 executable from a Windows/Linux laptop and expect it to run on the BeagleY-AI. Copy `.c`, `.sh`, and `Makefile` and compile on the board.

## 3. Create a first-frame preview

```sh
bash preview.sh demo_input.mp4 reference_grid.png
```

This produces a **320x240** image overlaid with a 20-pixel grid. If working headlessly, copy the preview to your laptop (run on laptop):

```sh
scp USER@BOARD_IP:~/hist_tracker/reference_grid.png .
```

Inspect the target in the **preview**, and write down its first-frame bounding box:

- `X`: left edge
- `Y`: top edge
- `BOX_W`: width
- `BOX_H`: height

Do **not** use coordinates from the full-resolution input video. The processing script scales/pads the input to 320x240, so coordinates must match the preview.

## 4. Run the demo and your own recorded video

The included demo clip contains a red moving object. With the default 320x240 padded frame, its reference box is approximately **X=55 Y=85 W=48 H=48**.

```sh
bash run_video.sh demo_input.mp4 result_demo.mp4 55 85 48 48
```

For your video:

```sh
bash preview.sh my_clip.mp4 reference_grid.png
bash run_video.sh my_clip.mp4 tracked_clip.mp4 100 80 45 45
```

Replace the example rectangle with coordinates from `reference_grid.png`.

Optional controls:

```sh
bash run_video.sh my_clip.mp4 tracked_clip.mp4 100 80 45 45 70 0.65
```

The final two numbers are `SEARCH_RADIUS` in pixels (default 60 in the BeagleY-AI video launcher; 120 if running the C executable directly) and `MIN_SCORE` from 0 to 1 (default 0.72). A larger radius handles faster movement at greater CPU cost. A lower confidence threshold is less strict but may match the wrong object.

Copy the result back to your laptop for viewing:

```sh
scp USER@BOARD_IP:~/hist_tracker/tracked_clip.mp4 .
```

Tracking status and bounding-box coordinates print to the terminal; results are written as MP4 video with green boxes for matches and red boxes for lost targets. Output video has no audio.

## Quick hardware smoke test

After installation on the BeagleY-AI, run:

```sh
make
time bash test.sh
```

The test creates `reference_grid.png` and `result_demo.mp4` in this folder and prints the encoded output's codec, dimensions, frame rate, and frame count. At the default settings, expect a 320×240 MP4 at 12 FPS with 60 frames and a final `PASS` line.

Divide the reported frame count by the `real` time in seconds to estimate end-to-end throughput. This timing includes preview generation, FFmpeg decoding and encoding, and the C tracker. Running `make` first keeps compilation out of the timing.

## 5. Optional USB webcam capture (V4L2 / UVC)

Recorded videos are the primary, supported use. A compatible **USB webcam** may also work after you identify its capture node. The following path is an **example only**; it may not be `/dev/video0` on your board.

```sh
sudo apt install -y v4l-utils
v4l2-ctl --list-devices
v4l2-ctl -d /dev/video0 --list-formats-ext
bash preview_usb.sh /dev/video0 usb_reference_grid.png
bash run_usb.sh /dev/video0 usb_result.mp4 100 80 40 40 15
```

The last command captures/annotates approximately **15 seconds** from the camera. Aim the camera so the target is in the reference rectangle when capture starts. The USB scripts default to 640x480 at 15 FPS camera input. Your camera may support different modes; override them as follows:

```sh
CAMERA_SIZE=1280x720 CAMERA_FPS=15 bash preview_usb.sh /dev/video0 usb_reference_grid.png
```

**CSI IMX219 cameras are different:** their raw Bayer frames require BeagleY-AI's TI ISP (typically a GStreamer `tiovxisp` pipeline and the correct device-tree overlay). Do not assume these USB scripts work with CSI cameras. Consult the official BeagleBoard camera docs to set up CSI separately.

## 6. Speed adjustments

Start with default 320x240 at 12 FPS. For faster processing, lower FPS:

```sh
TRACK_FPS=8 bash run_video.sh my_clip.mp4 tracked_clip.mp4 100 80 45 45 50
```

For larger objects/more detail, optionally raise resolution **for both preview and tracking**:

```sh
TRACK_WIDTH=480 TRACK_HEIGHT=360 bash preview.sh my_clip.mp4 ref480.png
TRACK_WIDTH=480 TRACK_HEIGHT=360 bash run_video.sh my_clip.mp4 tracked480.mp4 150 120 70 70 90
```

Tracking runs on the Arm Cortex-A CPU. Video throughput depends on source codec, resolution, and active board load. The smoke test passed on x86-64 Linux and on the BeagleY-AI (aarch64).

On the BeagleY-AI, the default test processed 60 frames at 320×240 in 5.068 s (11.8 FPS end to end). This includes preview generation, FFmpeg decoding and encoding, and tracking. The C tracker alone processed the same 60 predecoded RGB frames in 2.012 s (29.8 FPS).

## Files

| File | Role |
|---|---|
| `hist_tracker.c` | C11 colour histogram, search and drawing logic |
| `Makefile` | Compile natively for ARM64 with `make` |
| `common.sh` | Shared width/height/FPS and video filter |
| `preview.sh` | First-frame reference image |
| `run_video.sh` | Headless recorded-video tracking and MP4 output |
| `test.sh` | Smoke test using the bundled video |
| `preview_usb.sh`, `run_usb.sh` | Optional USB webcam helpers; not CSI |
| `demo_input.mp4` | Test video, with an initial reference rectangle at 55,85,48,48 after padding |
| `.gitignore` | Ignore native executable and generated media |
