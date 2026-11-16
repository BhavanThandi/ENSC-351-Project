#!/usr/bin/env bash
# Parameters shared by video and USB camera scripts.
# Override environment variables e.g. TRACK_WIDTH=480 TRACK_HEIGHT=360 ./run_video.sh ...
TRACK_WIDTH="${TRACK_WIDTH:-320}"
TRACK_HEIGHT="${TRACK_HEIGHT:-240}"
TRACK_FPS="${TRACK_FPS:-12}"

require_tools() {
    local tool
    for tool in "$@"; do
        if ! command -v "$tool" >/dev/null 2>&1; then
            echo "Missing required command: $tool" >&2
            echo "Install with: sudo apt update && sudo apt install -y build-essential ffmpeg" >&2
            exit 1
        fi
    done
}

validate_settings() {
    # Require even video dimensions for common MP4 encoders.
    if [[ ! "$TRACK_WIDTH" =~ ^[0-9]+$ || ! "$TRACK_HEIGHT" =~ ^[0-9]+$ || ! "$TRACK_FPS" =~ ^[0-9]+$ ]] ||
       (( TRACK_WIDTH < 64 || TRACK_HEIGHT < 64 || TRACK_FPS < 1 || TRACK_WIDTH % 2 || TRACK_HEIGHT % 2 )); then
        echo "Invalid TRACK_WIDTH/TRACK_HEIGHT/TRACK_FPS. Use even dimensions >=64 and FPS >=1." >&2
        exit 2
    fi
}

video_filter() {
    # Scale while retaining aspect ratio; pad to an exact size for tracker.
    printf 'scale=%s:%s:force_original_aspect_ratio=decrease,pad=%s:%s:(ow-iw)/2:(oh-ih)/2:color=black,fps=%s' \
        "$TRACK_WIDTH" "$TRACK_HEIGHT" "$TRACK_WIDTH" "$TRACK_HEIGHT" "$TRACK_FPS"
}

build_tracker() {
    local script_dir="$1"
    require_tools make gcc
    make -s -C "$script_dir"
}
