#!/usr/bin/env bash
# Optional: track a USB webcam for a fixed recording duration.
# CSI sensor cameras require a separate ISP/GStreamer pipeline.
set -euo pipefail
if (( $# < 7 || $# > 9 )); then
  echo "Usage: bash run_usb.sh /dev/videoX output.mp4 X Y BOX_W BOX_H SECONDS [RADIUS] [MIN_SCORE]" >&2
  echo "Example: bash run_usb.sh /dev/video0 usb_out.mp4 100 80 40 40 15 60 0.72" >&2
  exit 2
fi
script_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
source "$script_dir/common.sh"
require_tools ffmpeg make gcc
validate_settings
camera="$1"
output="$2"
seconds="$7"
if [[ ! "$seconds" =~ ^[0-9]+$ ]] || (( seconds < 1 )); then
  echo "SECONDS must be a positive whole number." >&2
  exit 2
fi
tracker_args=("$3" "$4" "$5" "$6")
if (( $# >= 8 )); then tracker_args+=("$8"); fi
if (( $# >= 9 )); then tracker_args+=("$9"); fi
build_tracker "$script_dir"
# Unlike a raw CSI sensor, most ordinary UVC USB webcams work through V4L2.
# NOTE: The object MUST be in the selection box when capture starts.
ffmpeg -hide_banner -loglevel error -nostdin -f v4l2 \
  -framerate "${CAMERA_FPS:-15}" -video_size "${CAMERA_SIZE:-640x480}" \
  -i "$camera" -t "$seconds" -vf "$(video_filter)" \
  -an -pix_fmt rgb24 -f rawvideo - | \
  "$script_dir/hist_tracker" "$TRACK_WIDTH" "$TRACK_HEIGHT" \
    "${tracker_args[@]}" | \
  ffmpeg -hide_banner -loglevel error -nostdin -y \
    -f rawvideo -pixel_format rgb24 -video_size "${TRACK_WIDTH}x${TRACK_HEIGHT}" \
    -framerate "$TRACK_FPS" -i - -an -c:v mpeg4 -q:v 5 -pix_fmt yuv420p "$output"
echo "USB camera tracking result: $output" >&2
