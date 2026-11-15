#!/usr/bin/env bash
# Optional: first-frame preview for a compatible V4L2 USB webcam.
# This script is NOT for the raw CSI IMX219 camera (requires a TI ISP pipeline).
set -euo pipefail
if (( $# < 1 || $# > 2 )); then
  echo "Usage: bash preview_usb.sh /dev/videoX [usb_reference_grid.png]" >&2
  exit 2
fi
source "$(dirname "${BASH_SOURCE[0]}")/common.sh"
require_tools ffmpeg
validate_settings
camera="$1"
output="${2:-usb_reference_grid.png}"
# A USB camera may need a different capture size or -input_format mjpeg.
ffmpeg -hide_banner -loglevel error -nostdin -y -f v4l2 \
  -framerate "${CAMERA_FPS:-15}" -video_size "${CAMERA_SIZE:-640x480}" -i "$camera" \
  -vf "$(video_filter),drawgrid=w=20:h=20:t=1:c=yellow@0.55" \
  -frames:v 1 "$output"
echo "USB camera reference image: $output"
