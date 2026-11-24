/*
 * stb_image_write_impl.c - the one place stb_image_write's code is compiled (see README.md).
 * No file output: Web only encodes JPEGs into memory.
 */
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include "stb_image_write.h"
