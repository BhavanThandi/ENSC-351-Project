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

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type (Debug, Release, RelWithDebInfo)" FORCE)
endif()

set(THREADS_PREFER_PTHREAD_FLAG ON)
find_package(Threads REQUIRED)

# ---- Shared utilities ---------------------------------------------------------
add_library(robot_common STATIC
    src/common/mailbox.c
    src/common/module_thread.c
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
target_link_libraries(robot_balance_hw_sim PUBLIC robot_balance_sim)

if(CMAKE_CROSSCOMPILING)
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
add_library(robot_vision STATIC src/vision/vision.c)
add_library(robot_behaviour STATIC src/behaviour/behaviour.c src/behaviour/controller.c)
add_library(robot_web STATIC
    src/web/web.c
    src/web/click_match.c
    src/web/mjpeg_parser.c
    src/web/video_stream.c
    src/web/web_auth.c
    src/web/web_messages.c)
find_package(PkgConfig REQUIRED)

pkg_check_modules(WEBSOCKETS REQUIRED IMPORTED_TARGET libwebsockets)
pkg_check_modules(JSONC REQUIRED IMPORTED_TARGET json-c)

target_link_libraries(robot_web PUBLIC
    PkgConfig::WEBSOCKETS
    PkgConfig::JSONC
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

# `cmake --install <build dir> --prefix <dir>` copies the programs and the webpage there
install(TARGETS robot balance_hwcheck balance_demo RUNTIME DESTINATION .)
install(DIRECTORY src/web/static DESTINATION .)

# ---- Host-only demo and tests -------------------------------------------------
if(NOT CMAKE_CROSSCOMPILING)
    enable_testing()

    add_executable(fake_demo tests/fake_demo.c)
    target_link_libraries(fake_demo PRIVATE robot_behaviour robot_fake)

    add_executable(test_mailbox tests/test_mailbox.c)
    target_link_libraries(test_mailbox PRIVATE robot_common)
    add_test(NAME mailbox COMMAND test_mailbox)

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

    # Real Balance module on the simulated robot (needs sim hardware)
    if(BALANCE_HW STREQUAL "sim")
        add_test(NAME balance_demo COMMAND balance_demo 8)
        add_test(NAME balance_demo_hold COMMAND balance_demo 6 hold)
    endif()
endif()
