#!/bin/sh
# Install (or update) the robot on the BeagleY-AI. Run ON THE BOARD as root,
# from a folder holding the cross-built `robot` and this repo's src/web/static
# and deploy/ folders, e.g. the folder `cmake --install build-bby --prefix ~/robot-pkg`
# produced plus deploy/:
#
#   sudo sh deploy/install.sh            install files, enable and (re)start the service
#   sudo sh deploy/install.sh --no-start install files only (a running robot is stopped)
#
# Files go to /opt/robot. robot.env and web_token there are never overwritten.
set -eu

DEST=/opt/robot
HERE=$(cd "$(dirname "$0")/.." && pwd)

if [ "$(id -u)" -ne 0 ]; then
    echo "run as root: sudo sh $0" >&2
    exit 1
fi
for f in "$HERE/robot" "$HERE/deploy/robot.service"; do
    [ -f "$f" ] || { echo "missing $f" >&2; exit 1; }
done
if [ -d "$HERE/static" ]; then
    STATIC="$HERE/static"
elif [ -d "$HERE/src/web/static" ]; then
    STATIC="$HERE/src/web/static"
else
    echo "missing static/ (the webpage)" >&2
    exit 1
fi

mkdir -p "$DEST"
systemctl stop robot 2>/dev/null || true
install -m 755 "$HERE/robot" "$DEST/robot"
for tool in balance_hwcheck balance_demo controller_demo vision_demo marker_check voice_demo; do
    if [ -f "$HERE/$tool" ]; then
        install -m 755 "$HERE/$tool" "$DEST/$tool"
    fi
done
install -m 755 "$HERE/deploy/camera_setup.sh" "$DEST/camera_setup.sh"
rm -rf "$DEST/static"
cp -r "$STATIC" "$DEST/static"
[ -f "$DEST/robot.env" ] || install -m 644 "$HERE/deploy/robot.env" "$DEST/robot.env"
install -m 644 "$HERE/deploy/robot.service" /etc/systemd/system/robot.service
systemctl daemon-reload
systemctl enable robot >/dev/null

if [ "${1:-}" = "--no-start" ]; then
    echo "installed to $DEST; start with: sudo systemctl start robot"
else
    systemctl restart robot
    sleep 3
    systemctl --no-pager --lines=15 status robot || true
fi
