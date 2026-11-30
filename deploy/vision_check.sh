#!/bin/bash
# Camera and Vision checks (docs/integration_test.md, step 2). Run ON THE BOARD from
# the installed package (e.g. ~/robot-pkg):
#
#   sudo bash deploy/vision_check.sh overlay   once: build + enable the IMX219 overlay, then reboot
#   sudo bash deploy/vision_check.sh test      after the reboot: camera setup + the Vision checks
#
# The camera ribbon goes in CSI0. `test` stops and waits (Enter) before each step, so
# there is time to place the tag. Every run's output is saved under ~/vision-logs/.
set -u

PKG=$(cd "$(dirname "$0")/.." && pwd)
DTS="$PKG/deploy/camera/k3-am67a-beagley-ai-csi0-imx219.dts"
DTBO_NAME=k3-am67a-beagley-ai-csi0-imx219.dtbo
OVERLAYS=/boot/firmware/overlays
EXTLINUX=/boot/firmware/extlinux/extlinux.conf
BASE_DTB=/boot/firmware/ti/k3-am67a-beagley-ai.dtb
DTB_SRC=/opt/source/dtb-6.1-Beagle   # headers for the overlay (on every BeagleY-AI image)
CAM=/dev/video-imx219-cam0

USER_HOME=$(getent passwd "${SUDO_USER:-$USER}" | cut -d: -f6)
LOGS="$USER_HOME/vision-logs/$(date +%Y%m%d-%H%M%S)"

die() { echo "ERROR: $*" >&2; exit 1; }
step() { echo; echo "=== $*"; }
wait_enter() { echo; read -r -p ">>> $* -- press Enter when ready " _; }

[ "$(id -u)" -eq 0 ] || die "run as root: sudo bash $0 ${1:-}"

# ---------------------------------------------------------------------------------
do_overlay() {
    step "Building the camera overlay"
    [ -f "$DTS" ] || die "missing $DTS"
    [ -d "$DTB_SRC" ] || die "missing $DTB_SRC (the overlay's headers)"
    command -v dtc >/dev/null && command -v fdtoverlay >/dev/null || die "need dtc + fdtoverlay (apt install device-tree-compiler)"
    local tmp
    tmp=$(mktemp -d)
    cpp -nostdinc -undef -x assembler-with-cpp -D__DTS__ \
        -I "$DTB_SRC/include" -I "$DTB_SRC/src/arm64" -I "$DTB_SRC/src/arm64/ti" \
        "$DTS" > "$tmp/pre.dts" || die "cpp failed"
    dtc -q -@ -I dts -O dtb -o "$tmp/$DTBO_NAME" "$tmp/pre.dts" || die "dtc failed"

    # Check it applies on top of everything already enabled, before touching boot.
    local current
    current=$(grep -E '^\s*fdtoverlays ' "$EXTLINUX" | head -1 | sed -E 's/^\s*fdtoverlays\s+//')
    [ -n "$current" ] || die "no fdtoverlays line in $EXTLINUX; add the overlay by hand"
    local args=()
    for o in $current; do
        [ "$(basename "$o")" = "$DTBO_NAME" ] && continue
        args+=("/boot/firmware$o")
    done
    fdtoverlay -i "$BASE_DTB" -o "$tmp/test.dtb" "${args[@]}" "$tmp/$DTBO_NAME" \
        || die "overlay does not apply to this kernel's device tree; boot config NOT changed"
    echo "overlay applies cleanly with: $current"

    step "Installing"
    cp "$tmp/$DTBO_NAME" "$OVERLAYS/" || die "copy to $OVERLAYS failed"
    if grep -qE "^\s*fdtoverlays .*$DTBO_NAME" "$EXTLINUX"; then
        echo "already in $EXTLINUX"
    else
        cp "$EXTLINUX" "$EXTLINUX.pre-camera.bak"
        sed -i -E "s|^(\s*fdtoverlays .*)$|\1 /overlays/$DTBO_NAME|" "$EXTLINUX"
        echo "added to $EXTLINUX (backup: $EXTLINUX.pre-camera.bak)"
    fi
    grep -E '^\s*fdtoverlays ' "$EXTLINUX"
    rm -rf "$tmp"
    echo
    echo "Done. Reboot (sudo reboot), then run: sudo bash $0 test"
    echo "If it doesn't boot: pick 'microSD (failsafe)' in the boot menu and copy the backup back."
}

# ---------------------------------------------------------------------------------
# Run vision_demo for $1 seconds into $2 and print a summary of the detections.
run_demo() {
    local secs=$1 out=$2
    "$PKG/vision_demo" "$secs" > "$out" 2>&1
    if grep -q "cannot start streaming\|no camera at" "$out"; then
        grep -m2 "^\[vision\]" "$out"
        die "the camera stopped streaming (log: $out)"
    fi
    awk '
        /^frame/ { n++ }
        /distance/ { seen++; d += $(NF-1); x += $6; if (min == "" || $(NF-1) < min) min = $(NF-1); if ($(NF-1) > max) max = $(NF-1) }
        END {
            if (n == 0) { print "  no frames at all (see log)"; exit }
            printf "  frames %d, tag seen in %d (%.0f%%)\n", n, seen, 100 * seen / n
            if (seen) printf "  distance avg %.2f m (min %.2f, max %.2f), offset_x avg %+.2f\n", d / seen, min, max, x / seen
        }' "$out"
    echo "  log: $out"
}

do_test() {
    mkdir -p "$LOGS"
    [ -n "${SUDO_USER:-}" ] && chown -R "$SUDO_USER" "$USER_HOME/vision-logs"
    [ -x "$PKG/vision_demo" ] && [ -x "$PKG/marker_check" ] || die "vision_demo/marker_check not in $PKG"

    step "1. Camera"
    if [ -d /proc/device-tree/chosen/overlays ] && ls /proc/device-tree/chosen/overlays | grep -q imx219; then
        echo "IMX219 overlay is loaded"
    else
        echo "WARNING: IMX219 overlay not loaded (run '$0 overlay' and reboot first)"
    fi
    sh "$PKG/deploy/camera_setup.sh" > "$LOGS/camera-setup.txt" 2>&1
    [ -e "$CAM" ] || { dmesg | grep -iE "imx219|csi" | tail -10; die "$CAM missing after camera setup (ribbon in CSI0? contacts the right way round?)"; }
    echo "$CAM is there"
    # One real frame, so a broken capture chain stops here instead of giving 0% everywhere.
    v4l2-ctl -d "$CAM" --set-fmt-video=width=1920,height=1080,pixelformat=RGGB \
        --stream-mmap --stream-count=2 --stream-to=/tmp/vision-probe.raw >> "$LOGS/camera-setup.txt" 2>&1
    [ "$(stat -c %s /tmp/vision-probe.raw 2>/dev/null || echo 0)" -ge 2073600 ] \
        || { tail -5 "$LOGS/camera-setup.txt"; die "the camera gives no frames (log: $LOGS/camera-setup.txt)"; }
    rm -f /tmp/vision-probe.raw
    echo "camera streams"

    step "2. Distance at 2.0 m (15 s)"
    wait_enter "Hold the tag still, facing the camera, at a TAPE-MEASURED 2.0 m, centred"
    run_demo 15 "$LOGS/2m-centre.txt"
    echo "  expect: about 2.0 m, offset_x near 0"

    step "3. Left/right (10 s)"
    wait_enter "Same distance, move the tag to the LEFT side of the picture (from the camera's view)"
    run_demo 10 "$LOGS/2m-left.txt"
    echo "  expect: offset_x NEGATIVE"

    step "4. FOCAL_PX check (10 s recording at 2.0 m)"
    wait_enter "Tag still and centred again at exactly 2.0 m"
    local clip=/tmp/vision-2m.raw
    v4l2-ctl -d "$CAM" --set-fmt-video=width=1920,height=1080,pixelformat=RGGB \
        --stream-mmap --stream-count=150 --stream-to="$clip" > "$LOGS/record.txt" 2>&1 \
        || die "recording failed (see $LOGS/record.txt)"
    "$PKG/marker_check" "$clip" 2.0 4 > "$LOGS/marker_check.txt" 2>&1
    tail -2 "$LOGS/marker_check.txt"
    echo "  FOCAL_PX is now 1520 (src/vision/frame_source.h); change it if this differs by more than ~2%"
    rm -f "$clip"

    for m in 1 2 3; do
        step "5. Walking at $m m (20 s)"
        wait_enter "Wear the tag on your chest and walk side to side at a normal pace, about $m m away"
        run_demo 20 "$LOGS/walk-${m}m.txt"
    done

    [ -n "${SUDO_USER:-}" ] && chown -R "$SUDO_USER" "$USER_HOME/vision-logs"
    step "Done. All logs: $LOGS"
    echo "Still to do by hand: give each person a DIFFERENT tag ID (printed with >= 1.6 cm extra white margin)."
}

case "${1:-}" in
    overlay) do_overlay ;;
    test) do_test ;;
    *) echo "usage: sudo bash $0 overlay|test" >&2; exit 1 ;;
esac
