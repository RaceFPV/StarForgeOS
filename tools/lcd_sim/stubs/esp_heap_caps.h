// Host stub for the S3-touch PSRAM framebuffer allocation.
#pragma once
#include <stddef.h>
#include <stdlib.h>

#define MALLOC_CAP_SPIRAM   0x01
#define MALLOC_CAP_INTERNAL 0x02
#define MALLOC_CAP_8BIT     0x04

static inline void* heap_caps_malloc(size_t size, unsigned caps) {
    (void)caps;
    return malloc(size);
}
