/*
 * stb_image_write_impl.c - the one place stb_image_write's code is compiled (see README.md).
 * CMake defines STBI_WRITE_NO_STDIO for this file and for everything that links robot_stb:
 * no file output, Web only encodes JPEGs into memory.
 */
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
