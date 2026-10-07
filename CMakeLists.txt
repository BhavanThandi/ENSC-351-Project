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

# ---- Modules (one library each, so test programs can pick and choose) ----------
add_library(robot_balance STATIC src/balance/balance.c)
add_library(robot_vision STATIC src/vision/vision.c)
add_library(robot_behaviour STATIC src/behaviour/behaviour.c src/behaviour/controller.c)
add_library(robot_web STATIC src/web/web.c)
add_library(robot_reid STATIC src/reid/reid.c)
add_library(robot_voice STATIC src/voice/voice.c)
foreach(module robot_balance robot_vision robot_behaviour robot_web robot_reid robot_voice)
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

# `cmake --install <build dir> --prefix <dir>` copies the program and the webpage there
install(TARGETS robot RUNTIME DESTINATION .)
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

    add_test(NAME fake_demo COMMAND fake_demo 2)
endif()
