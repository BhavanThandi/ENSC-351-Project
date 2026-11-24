/*
 * jpeg_encode.c - see jpeg_encode.h.
 */
#include "web/jpeg_encode.h"

#include <stdbool.h>
#include <string.h>

#include <stb_image_write.h>

/* Where stb's writer puts the bytes: a fixed buffer that refuses to overflow. */
typedef struct {
    uint8_t *out;
    size_t cap;
    size_t len;
    bool overflow;
} jpeg_sink_t;

static void sink_write(void *context, void *data, int size)
{
    jpeg_sink_t *sink = context;

    if (sink->overflow || size <= 0) {
        return;
    }
    if ((size_t)size > sink->cap - sink->len) {
        sink->overflow = true;
        return;
    }
    memcpy(sink->out + sink->len, data, (size_t)size);
    sink->len += (size_t)size;
}

size_t jpeg_encode_rgb(const uint8_t *rgb, int width, int height, int quality, uint8_t *out,
                       size_t cap)
{
    if (rgb == NULL || out == NULL || cap == 0 || width <= 0 || height <= 0 || quality < 1 ||
        quality > 100) {
        return 0;
    }
    jpeg_sink_t sink = { .out = out, .cap = cap };
    if (!stbi_write_jpg_to_func(sink_write, &sink, width, height, 3, rgb, quality) ||
        sink.overflow) {
        return 0;
    }
    return sink.len;
}
