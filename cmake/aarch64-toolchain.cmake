# Cross-compile for the BeagleY-AI (TI AM67A, ARM64 Linux).
#
#   cmake -S . -B build-bby -DCMAKE_TOOLCHAIN_FILE=cmake/aarch64-toolchain.cmake
#   cmake --build build-bby
#
# Needs the aarch64-linux-gnu cross compiler on the PATH
# (Debian/Ubuntu: sudo apt install gcc-aarch64-linux-gnu).

set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
# Where the board's ARM64 libraries and headers (incl. libwebsockets, json-c) come from.
# Picked in this order:
#   1. -DBBY_SYSROOT=<dir>
#   2. the BBY_SYSROOT environment variable
#   3. ~/arm64-sysroot-trixie, if it exists
#   4. none: the system's ARM64 multiarch packages (dpkg --add-architecture arm64, then
#      apt install libwebsockets-dev:arm64 libjson-c-dev:arm64)
#
# Use a sysroot copied from the board (1-3), not the multiarch packages (4). The course
# VM is Debian 12 (libwebsockets 4.1.x, libwebsockets.so.17) but the BeagleY-AI is
# Debian 13 (libwebsockets 4.3.x, libwebsockets.so.19). A multiarch build can link fine
# and then fail to run on the board because of that version mismatch. The README
# ("Cross build") shows how to make the sysroot: copy /usr/include and
# /usr/lib/aarch64-linux-gnu (plus the /usr/lib/ld-linux-aarch64.so.1 loader link) from
# the board, and add a "lib -> usr/lib" symlink if the sysroot has none.
if(NOT DEFINED BBY_SYSROOT AND DEFINED ENV{BBY_SYSROOT})
    set(BBY_SYSROOT "$ENV{BBY_SYSROOT}")
endif()
if(NOT DEFINED BBY_SYSROOT AND EXISTS "$ENV{HOME}/arm64-sysroot-trixie")
    set(BBY_SYSROOT "$ENV{HOME}/arm64-sysroot-trixie")
endif()

if(BBY_SYSROOT)
    set(CMAKE_SYSROOT "${BBY_SYSROOT}")
    set(CMAKE_FIND_ROOT_PATH "${CMAKE_SYSROOT}")
    set(_bby_root "${CMAKE_SYSROOT}")
else()
    set(_bby_root "")
endif()

# pkg-config must look only at ARM64 .pc files, never the host's x86-64 ones
# (used for libwebsockets and json-c).
set(ENV{PKG_CONFIG_SYSROOT_DIR} "${_bby_root}")
set(ENV{PKG_CONFIG_LIBDIR}
    "${_bby_root}/usr/lib/aarch64-linux-gnu/pkgconfig:${_bby_root}/usr/share/pkgconfig")

set(CMAKE_C_COMPILER aarch64-linux-gnu-gcc)
set(CMAKE_CXX_COMPILER aarch64-linux-gnu-g++)

# With a sysroot, link against its (newer) glibc and shared libraries rather than the
# cross compiler's own, which is older than the board's Debian 13 libraries need.
if(BBY_SYSROOT)
    set(CMAKE_EXE_LINKER_FLAGS_INIT "")
    foreach(_dir "${CMAKE_SYSROOT}/usr/lib/aarch64-linux-gnu" "${CMAKE_SYSROOT}/usr/lib")
        string(APPEND CMAKE_EXE_LINKER_FLAGS_INIT " -L${_dir} -Wl,-rpath-link,${_dir}")
    endforeach()
endif()

# Use host programs (cmake, etc.) but only target headers/libraries.
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
