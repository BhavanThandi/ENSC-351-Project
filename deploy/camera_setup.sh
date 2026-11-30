#!/bin/sh
# Set up the IMX219 camera after a boot (run as root). robot.service runs this before
# every start; deploy/vision_check.sh runs it too.
#
# beagle-camera-setup configures the sensor and the CSI bridge, but on the 7.2 kernel
# the capture chain has one more block, the "30102000.ticsi2rx" subdev, which it
# leaves at UYVY8 640x480. Streaming then fails with "Broken pipe" (EPIPE: the formats
# along the chain don't match). So set that block to the sensor's format too.
# Found 2026-11-28; on an older kernel without that block the second step is skipped.
set -u

if ! command -v beagle-camera-setup >/dev/null 2>&1; then
    echo "camera_setup: no beagle-camera-setup (not a BeagleY-AI image?)" >&2
    exit 1
fi
beagle-camera-setup || exit 1

FMT="SRGGB8_1X8/1920x1080"
for m in /dev/media*; do
    [ -e "$m" ] || continue
    if media-ctl -d "$m" -p 2>/dev/null | grep -q '"30102000.ticsi2rx"'; then
        media-ctl -d "$m" -V "\"30102000.ticsi2rx\":0 [fmt:$FMT field:none]" || exit 1
        echo "camera_setup: 30102000.ticsi2rx set to $FMT on $m"
    fi
done
