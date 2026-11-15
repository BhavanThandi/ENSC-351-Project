#!/usr/bin/env bash
# Save a 320x240 (default) first-frame reference image, with 20-pixel grid.
set -euo pipefail

if (( $# < 1 || $# > 2 )); then
    echo "Usage: bash preview.sh input.mp4 [reference_grid.png]" >&2
    exit 2
fi
source "$(dirname "${BASH_SOURCE[0]}")/common.sh"
require_tools ffmpeg
validate_settings

input="$1"
output="${2:-reference_grid.png}"
if [[ ! -f "$input" ]]; then echo "No such input video: $input" >&2; exit 1; fi

# Same filter as run_video.sh, plus a grid only on the preview image.
ffmpeg -hide_banner -loglevel error -nostdin -y -i "$input" \
  -vf "$(video_filter),drawgrid=w=20:h=20:t=1:c=yellow@0.55" -frames:v 1 "$output"
echo "Preview written to: $output (size ${TRACK_WIDTH}x${TRACK_HEIGHT})"
echo "Read X/Y/W/H from THIS image, not from the original full-resolution clip."
