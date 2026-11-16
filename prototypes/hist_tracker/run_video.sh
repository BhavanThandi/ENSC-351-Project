#!/usr/bin/env bash
# Track a colour target in a recorded clip on BeagleY-AI; saves annotated MP4.
# The tracker algorithm runs natively in C, not in Python/OpenCV.
set -euo pipefail

if (( $# < 6 || $# > 8 )); then
    echo "Usage: bash run_video.sh input.mp4 output.mp4 X Y BOX_W BOX_H [SEARCH_RADIUS] [MIN_SCORE]" >&2
    echo "Example: bash run_video.sh demo_input.mp4 result.mp4 55 85 48 48 60 0.72" >&2
    exit 2
fi
script_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
source "$script_dir/common.sh"
require_tools ffmpeg make gcc
validate_settings

input="$1"
output="$2"
shift 2
if [[ ! -f "$input" ]]; then echo "No such input video: $input" >&2; exit 1; fi
if [[ "$input" -ef "$output" ]]; then echo "Input/output must differ." >&2; exit 2; fi

build_tracker "$script_dir"

# On the Arm CPU, default to a tighter search (60 px) to save computation.
# Specify a larger value as the 7th positional argument for faster targets.
tracker_args=("$@")
if (( ${#tracker_args[@]} == 4 )); then tracker_args+=(60); fi

# All arguments to the C program are numbers measured in the padded preview.
# Both FFmpeg processes are headless. Codec 'mpeg4' does not require libx264.
echo "Processing at ${TRACK_WIDTH}x${TRACK_HEIGHT}, ${TRACK_FPS}fps..." >&2
ffmpeg -hide_banner -loglevel error -nostdin -i "$input" \
  -vf "$(video_filter)" -an -pix_fmt rgb24 -f rawvideo - | \
  "$script_dir/hist_tracker" "$TRACK_WIDTH" "$TRACK_HEIGHT" "${tracker_args[@]}" | \
  ffmpeg -hide_banner -loglevel error -nostdin -y \
    -f rawvideo -pixel_format rgb24 -video_size "${TRACK_WIDTH}x${TRACK_HEIGHT}" \
    -framerate "$TRACK_FPS" -i - -an -c:v mpeg4 -q:v 5 -pix_fmt yuv420p "$output"
echo "Tracked output saved to: $output" >&2
