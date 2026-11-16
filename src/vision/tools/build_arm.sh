#!/bin/bash
# Build vision_demo and marker_check for the BeagleY-AI without the Web libraries.
# Run from the repo folder.   Usage: bash src/vision/tools/build_arm.sh
# (Set CC=gcc to build for this PC instead, to check the script.)
set -e
[ -f src/vision/vision.c ] || { echo "Run this from the repo folder"; exit 1; }
CC=${CC:-aarch64-linux-gnu-gcc}
OUT=build-vision-arm
rm -rf $OUT && mkdir -p $OUT/obj
INC="-Iinclude -Isrc -Ithird_party/apriltag"

# Our code: strict warnings, like the real build.
OURS="src/common/mailbox.c src/common/module_thread.c src/common/time_util.c
      src/vision/vision.c src/vision/frame_source.c src/vision/crops.c src/vision/tracker.c
      src/vision/geometry.c src/vision/bayer.c src/vision/marker.c"
for f in $OURS; do
  $CC -std=c11 -Wall -Wextra -Werror -O2 -D_POSIX_C_SOURCE=200809L $INC -c $f -o $OUT/obj/$(basename $f .c).o
done

# The AprilTag library: third-party, warnings off.
T=third_party/apriltag
THEIRS="$T/apriltag.c $T/apriltag_quad_thresh.c $T/tag36h11.c
  $T/common/g2d.c $T/common/homography.c $T/common/image_u8.c $T/common/image_u8_parallel.c
  $T/common/image_u8x3.c $T/common/matd.c $T/common/pam.c $T/common/pnm.c
  $T/common/pthreads_cross.c $T/common/string_util.c $T/common/svd22.c $T/common/time_util.c
  $T/common/unionfind.c $T/common/workerpool.c $T/common/zarray.c $T/common/zhash.c
  $T/common/zmaxheap.c"
for f in $THEIRS; do
  $CC -std=gnu99 -w -O2 -D_GNU_SOURCE $INC -c $f -o $OUT/obj/at_$(basename $f .c).o
done

# Link the two tools. -static: no dependence on the board's library versions.
for tool in src/vision/tools/vision_demo.c src/vision/tools/marker_check.c; do
  name=$(basename $tool .c)
  $CC -std=c11 -Wall -Wextra -Werror -O2 -D_POSIX_C_SOURCE=200809L $INC -static \
      $tool $OUT/obj/*.o -o $OUT/$name -lpthread -lm
done
file $OUT/vision_demo $OUT/marker_check
echo "Built: $OUT/vision_demo and $OUT/marker_check"
