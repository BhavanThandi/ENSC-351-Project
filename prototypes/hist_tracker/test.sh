#!/usr/bin/env bash
# On-board smoke test with bundled recorded clip.
set -euo pipefail
script_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
cd "$script_dir"
echo '=== CPU architecture ==='
uname -m
echo '=== Make and preview ==='
bash preview.sh demo_input.mp4 reference_grid.png
echo '=== Track bundled demo ==='
bash run_video.sh demo_input.mp4 result_demo.mp4 55 85 48 48 60 0.72
echo '=== Output video properties ==='
ffprobe -v error -select_streams v:0 \
  -show_entries stream=codec_name,width,height,avg_frame_rate,nb_frames \
  -of default=noprint_wrappers=1 result_demo.mp4
echo 'PASS: The tracker compiled and the recorded-video pipeline produced result_demo.mp4'
