cmake_minimum_required(VERSION 3.18)

project(ensc351_robot
    DESCRIPTION "ENSC 351 self-balancing person-following robot (BeagleY-AI)"
    LANGUAGES C)

# ---- Compiler settings --------------------------------------------------------
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF) # -std=c11, not -std=gnu11
add_compile_options(-Wall -Wextra -Werror)
add_compile_definitions(_POSIX_C_SOURCE=200809L)

# Default: optimised for the board (cross-compiling, or building on an ARM64 board),
# Debug on a PC. A Debug build runs Vision's tag detector ~4.7x slower on the board
# (264 vs 56 ms a frame, 2026-11-29), i.e. ~3 frames a second instead of ~9+.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    if(CMAKE_CROSSCOMPILING OR CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
        set(_default_build_type Release)
    else()
        set(_default_build_type Debug)
    endif()
    set(CMAKE_BUILD_TYPE ${_default_build_type} CACHE STRING "Build type (Debug, Release, RelWithDebInfo)" FORCE)
endif()

set(THREADS_PREFER_PTHREAD_FLAG ON)
find_package(Threads REQUIRED)

# ---- Shared utilities ---------------------------------------------------------
add_library(robot_common STATIC
    src/common/mailbox.c
    src/common/module_thread.c
    src/common/sd_notify.c
    src/common/time_util.c)
# include/ for interfaces and common headers; src/ for module headers ("balance/balance.h")
target_include_directories(robot_common PUBLIC include src)
target_link_libraries(robot_common PUBLIC Threads::Threads m)

# ---- Balance internals ----------------------------------------------------------
# Pure control code (no hardware), shared by the real module and the tests.
add_library(robot_balance_core STATIC
    src/balance/balance_control.c
    src/balance/comp_filter.c
    src/balance/pid.c
    src/balance/wheel_speed.c)
target_link_libraries(robot_balance_core PUBLIC robot_common)

# Simulated robot (physics model), for tests and the host build.
add_library(robot_balance_sim STATIC src/balance/sim/robot_sim.c)
target_link_libraries(robot_balance_sim PUBLIC robot_common)

# Hardware backends. Both always build (so the host build compile-checks the real
# drivers); BALANCE_HW picks the one the robot program uses.
add_library(robot_balance_hw_linux STATIC
    src/balance/hw/balance_hw_linux.c
    src/balance/hw/encoder.c
    src/balance/hw/mpu6050.c
    src/balance/hw/pwm.c)
target_link_libraries(robot_balance_hw_linux PUBLIC robot_common)
add_library(robot_balance_hw_sim STATIC src/balance/hw/balance_hw_sim.c)
target_link_libraries(robot_balance_hw_sim PUBLIC robot_balance_sim robot_balance_core)

# Real hardware when building for the board: cross-compiling, or building natively ON the
# board (an ARM64 Linux machine). Simulated robot on a PC.
if(CMAKE_CROSSCOMPILING OR CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
    set(BALANCE_HW_DEFAULT linux)
else()
    set(BALANCE_HW_DEFAULT sim)
endif()
set(BALANCE_HW ${BALANCE_HW_DEFAULT} CACHE STRING
    "Balance hardware: linux (real robot) or sim (simulated robot)")
set_property(CACHE BALANCE_HW PROPERTY STRINGS linux sim)
if(NOT BALANCE_HW MATCHES "^(linux|sim)$")
    message(FATAL_ERROR "BALANCE_HW must be linux or sim, not '${BALANCE_HW}'")
endif()
message(STATUS "Balance hardware backend: ${BALANCE_HW}")

# ---- Modules (one library each, so test programs can pick and choose) ----------
add_library(robot_balance STATIC src/balance/balance.c)
target_link_libraries(robot_balance PUBLIC robot_balance_core robot_balance_hw_${BALANCE_HW})
# AprilTag marker detector (third-party, BSD 2-Clause; see third_party/apriltag/LICENSE.md).
# Warnings are switched off for it: -Werror applies to our code, not theirs.
add_library(robot_apriltag STATIC
    third_party/apriltag/apriltag.c
    third_party/apriltag/apriltag_quad_thresh.c
    third_party/apriltag/tag36h11.c
    third_party/apriltag/common/g2d.c
    third_party/apriltag/common/homography.c
    third_party/apriltag/common/image_u8.c
    third_party/apriltag/common/image_u8_parallel.c
    third_party/apriltag/common/image_u8x3.c
    third_party/apriltag/common/matd.c
    third_party/apriltag/common/pam.c
    third_party/apriltag/common/pnm.c
    third_party/apriltag/common/pthreads_cross.c
    third_party/apriltag/common/string_util.c
    third_party/apriltag/common/svd22.c
    third_party/apriltag/common/time_util.c
    third_party/apriltag/common/unionfind.c
    third_party/apriltag/common/workerpool.c
    third_party/apriltag/common/zarray.c
    third_party/apriltag/common/zhash.c
    third_party/apriltag/common/zmaxheap.c)
set_target_properties(robot_apriltag PROPERTIES C_STANDARD 99 C_EXTENSIONS ON)
target_compile_definitions(robot_apriltag PRIVATE _GNU_SOURCE)
target_compile_options(robot_apriltag PRIVATE -w)
target_include_directories(robot_apriltag SYSTEM PUBLIC third_party/apriltag)
target_link_libraries(robot_apriltag PUBLIC Threads::Threads m)

add_library(robot_vision STATIC
    src/vision/vision.c
    src/vision/frame_source.c
    src/vision/crops.c
    src/vision/tracker.c
    src/vision/geometry.c
    src/vision/bayer.c
    src/vision/marker.c)
target_link_libraries(robot_vision PUBLIC robot_apriltag)
add_library(robot_behaviour STATIC
    src/behaviour/behaviour.c
    src/behaviour/behaviour_logic.c
    src/behaviour/controller.c
    src/behaviour/controller_evdev.c
    src/behaviour/controller_map.c)
# JPEG writer for the webpage's video (third-party, public domain / MIT; see third_party/stb/).
# Like robot_apriltag: warnings off, so -Werror applies to our code, not theirs.
add_library(robot_stb STATIC third_party/stb/stb_image_write_impl.c)
# Always optimised, even in Debug builds: it is not our code to step through, and -O2 halves
# the encode time per frame (see src/web/vision_video.h).
target_compile_options(robot_stb PRIVATE -w -O2)
target_compile_definitions(robot_stb PUBLIC STBI_WRITE_NO_STDIO)
target_include_directories(robot_stb SYSTEM PUBLIC third_party/stb)
target_link_libraries(robot_stb PUBLIC m)

add_library(robot_web STATIC
    src/web/web.c
    src/web/click_match.c
    src/web/jpeg_encode.c
    src/web/mjpeg_parser.c
    src/web/video_stream.c
    src/web/vision_video.c
    src/web/web_auth.c
    src/web/web_messages.c)
find_package(PkgConfig REQUIRED)

pkg_check_modules(WEBSOCKETS REQUIRED IMPORTED_TARGET libwebsockets)
pkg_check_modules(JSONC REQUIRED IMPORTED_TARGET json-c)

target_link_libraries(robot_web PUBLIC
    PkgConfig::WEBSOCKETS
    PkgConfig::JSONC
    robot_stb
)
add_library(robot_reid STATIC src/reid/reid.c)
add_library(robot_voice STATIC src/voice/voice.c)
foreach(module robot_vision robot_behaviour robot_web robot_reid robot_voice)
    target_link_libraries(${module} PUBLIC robot_common)
endforeach()

# ---- Fake data (built for both targets, so e.g. Balance can be tested on the board) ----
add_library(robot_fake STATIC
    fake/fake_balance.c
    fake/fake_inputs.c
    fake/fake_reid.c
    fake/fake_runner.c
    fake/fake_scene.c
    fake/fake_vision.c
    fake/fake_web.c)
target_include_directories(robot_fake PUBLIC fake)
target_link_libraries(robot_fake PUBLIC robot_common)

# ---- The robot program --------------------------------------------------------
# Vision tool: run the marker detector over a raw camera recording.
add_executable(vision_demo src/vision/tools/vision_demo.c)
target_link_libraries(vision_demo PRIVATE robot_vision)
add_executable(marker_check src/vision/tools/marker_check.c)
target_link_libraries(marker_check PRIVATE robot_vision)
# Synthetic raw clips with AprilTags, for testing Vision without a camera.
add_library(robot_vision_testclip STATIC src/vision/tools/test_clip.c)
target_link_libraries(robot_vision_testclip PUBLIC robot_vision)
add_executable(make_test_clip src/vision/tools/make_test_clip.c)
target_link_libraries(make_test_clip PRIVATE robot_vision_testclip)
# Printable tag36h11 tags at the size Vision expects (vector PDF).
add_executable(make_tag_pdf src/vision/tools/make_tag_pdf.c)
target_link_libraries(make_tag_pdf PRIVATE robot_vision)

add_executable(robot src/app/main.c)
target_link_libraries(robot PRIVATE
    robot_balance robot_vision robot_behaviour robot_web robot_reid robot_voice)

# Balance tools (see src/balance/README.md):
#   balance_hwcheck - check the Balance hardware piece by piece
#   balance_demo    - the real Balance module with stand-in Behaviour commands
#                     (`balance_demo 0 hold` = just balance in place)
add_executable(balance_hwcheck src/balance/tools/balance_hwcheck.c)
target_link_libraries(balance_hwcheck PRIVATE robot_balance_core robot_balance_hw_${BALANCE_HW})
add_executable(balance_demo src/balance/tools/balance_demo.c)
target_link_libraries(balance_demo PRIVATE robot_balance robot_fake)
add_executable(voice_demo src/voice/tools/voice_demo.c)
target_link_libraries(voice_demo PRIVATE robot_voice)
# Controller tool (see src/behaviour/README.md): only the controller module,
# prints connected/sticks/buttons at 10 Hz
add_executable(controller_demo src/behaviour/tools/controller_demo.c)
target_link_libraries(controller_demo PRIVATE robot_behaviour)

# `cmake --install <build dir> --prefix <dir>` copies the programs and the webpage there
install(TARGETS robot balance_hwcheck balance_demo voice_demo controller_demo vision_demo marker_check
        RUNTIME DESTINATION .)
install(DIRECTORY src/web/static DESTINATION .)
install(FILES deploy/robot.service deploy/robot.env DESTINATION deploy)
install(PROGRAMS deploy/install.sh deploy/vision_check.sh deploy/camera_setup.sh DESTINATION deploy)
install(FILES deploy/camera/k3-am67a-beagley-ai-csi0-imx219.dts DESTINATION deploy/camera)

# ---- Host-only demo and tests -------------------------------------------------
if(NOT CMAKE_CROSSCOMPILING)
    enable_testing()

    add_executable(fake_demo tests/fake_demo.c)
    target_link_libraries(fake_demo PRIVATE robot_behaviour robot_fake)

    add_executable(test_mailbox tests/test_mailbox.c)
    target_link_libraries(test_mailbox PRIVATE robot_common)
    add_test(NAME mailbox COMMAND test_mailbox)

    add_executable(test_vision_tracker tests/test_vision_tracker.c)
    target_link_libraries(test_vision_tracker PRIVATE robot_vision)
    add_test(NAME vision_tracker COMMAND test_vision_tracker)

    add_executable(test_vision_geometry tests/test_vision_geometry.c)
    target_link_libraries(test_vision_geometry PRIVATE robot_vision)
    add_test(NAME vision_geometry COMMAND test_vision_geometry)

    add_executable(test_vision_bayer tests/test_vision_bayer.c)
    target_link_libraries(test_vision_bayer PRIVATE robot_vision)
    add_test(NAME vision_bayer COMMAND test_vision_bayer)

    add_executable(test_vision_marker tests/test_vision_marker.c)
    target_link_libraries(test_vision_marker PRIVATE robot_vision)
    add_test(NAME vision_marker COMMAND test_vision_marker)

    # Whole Vision module on a generated recording (no camera needed)
    add_executable(test_vision_pipeline tests/test_vision_pipeline.c)
    target_link_libraries(test_vision_pipeline PRIVATE robot_vision)
    add_test(NAME vision_pipeline COMMAND test_vision_pipeline)

    # Whole Vision module on synthetic clips: distance, offsets, IDs, click, Re-ID, crops
    add_executable(test_vision_e2e tests/test_vision_e2e.c)
    target_link_libraries(test_vision_e2e PRIVATE robot_vision_testclip)
    add_test(NAME vision_e2e COMMAND test_vision_e2e)

    # Vision keeps publishing when the camera fails, and reopens it
    add_executable(test_vision_recover tests/test_vision_recover.c)
    target_link_libraries(test_vision_recover PRIVATE robot_vision_testclip)
    add_test(NAME vision_recover COMMAND test_vision_recover)

    add_executable(test_vision_crops tests/test_vision_crops.c)
    target_link_libraries(test_vision_crops PRIVATE robot_vision)
    add_test(NAME vision_crops COMMAND test_vision_crops)

    add_executable(test_fake_data tests/test_fake_data.c)
    target_link_libraries(test_fake_data PRIVATE robot_fake)
    add_test(NAME fake_data COMMAND test_fake_data)

    add_executable(test_web tests/test_web.c)
    target_link_libraries(test_web PRIVATE robot_web)
    add_test(NAME web COMMAND test_web)

    add_executable(test_mjpeg_parser tests/test_mjpeg_parser.c)
    target_link_libraries(test_mjpeg_parser PRIVATE robot_web)
    add_test(NAME mjpeg_parser COMMAND test_mjpeg_parser)

    add_executable(test_click_match tests/test_click_match.c)
    target_link_libraries(test_click_match PRIVATE robot_web)
    add_test(NAME click_match COMMAND test_click_match)

    add_executable(test_web_auth tests/test_web_auth.c)
    target_link_libraries(test_web_auth PRIVATE robot_web)
    add_test(NAME web_auth COMMAND test_web_auth)

    add_executable(test_video_stream tests/test_video_stream.c)
    target_link_libraries(test_video_stream PRIVATE robot_web)
    add_test(NAME video_stream COMMAND test_video_stream)

    add_executable(test_jpeg_encode tests/test_jpeg_encode.c)
    target_link_libraries(test_jpeg_encode PRIVATE robot_web)
    add_test(NAME jpeg_encode COMMAND test_jpeg_encode)

    add_executable(test_vision_video tests/test_vision_video.c)
    target_link_libraries(test_vision_video PRIVATE robot_web)
    add_test(NAME vision_video COMMAND test_vision_video)

    add_executable(test_reid tests/test_reid.c)
    target_link_libraries(test_reid PRIVATE robot_reid robot_fake)
    add_test(NAME reid COMMAND test_reid)

    add_executable(test_controller_map tests/test_controller_map.c)
    target_link_libraries(test_controller_map PRIVATE robot_behaviour)
    add_test(NAME controller_map COMMAND test_controller_map)
    # No controller: the demo must still run and exit cleanly
    add_test(NAME controller_demo COMMAND controller_demo -t 1 /nonexistent/event0)

    add_test(NAME fake_demo COMMAND fake_demo 2)

    # Real Web module + FAKE Vision boxes, for developing the webpage (see the file header)
    add_executable(web_demo tests/web_demo.c)
    target_link_libraries(web_demo PRIVATE robot_web robot_fake)

    add_executable(test_balance_control tests/test_balance_control.c)
    target_link_libraries(test_balance_control PRIVATE robot_balance_core)
    add_test(NAME balance_control COMMAND test_balance_control)

    add_executable(test_balance_sim tests/test_balance_sim.c)
    target_link_libraries(test_balance_sim PRIVATE robot_balance_core robot_balance_sim)
    add_test(NAME balance_sim COMMAND test_balance_sim)

    add_executable(test_behaviour_logic tests/test_behaviour_logic.c)
    target_link_libraries(test_behaviour_logic PRIVATE robot_behaviour m)
    add_test(NAME behaviour_logic COMMAND test_behaviour_logic)

    add_executable(test_sd_notify tests/test_sd_notify.c)
    target_link_libraries(test_sd_notify PRIVATE robot_common)
    add_test(NAME sd_notify COMMAND test_sd_notify)

    # Real Balance module on the simulated robot (needs sim hardware)
    if(BALANCE_HW STREQUAL "sim")
        add_test(NAME balance_demo COMMAND balance_demo 8)
        add_test(NAME balance_demo_hold COMMAND balance_demo 6 hold)
        add_test(NAME balance_demo_drive COMMAND balance_demo 6 drive)
    endif()
endif()
