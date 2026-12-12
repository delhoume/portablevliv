#include "plugin.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int accepts(const char *path, char *error, size_t error_size) {
    size_t length = strlen(path);
    const char suffix[] = ".fixture";
    (void)error;
    (void)error_size;
    return length >= sizeof(suffix) - 1 &&
           strcmp(path + length - (sizeof(suffix) - 1), suffix) == 0;
}

static void *open_image(const char *path, char *error, size_t error_size) {
    (void)path;
    void *image = malloc(1);
    if (!image)
        snprintf(error, error_size, "Out of memory");
    return image;
}

static void close_image(void *image) { free(image); }
static uint32_t level_count(void *image) { (void)image; return 2; }

static int level_size(void *image, uint32_t level, uint32_t *width, uint32_t *height,
                      char *error, size_t error_size) {
    (void)image;
    if (level >= 2) {
        snprintf(error, error_size, "Invalid level");
        return 0;
    }
    *width = *height = 4u >> level;
    return 1;
}

static int read_region(void *image, uint32_t level, uint32_t x, uint32_t y,
                       uint32_t width, uint32_t height, uint8_t *rgba,
                       char *error, size_t error_size) {
    (void)image;
    (void)level;
    (void)x;
    (void)y;
    (void)error;
    (void)error_size;
    for (size_t i = 0; i < (size_t)width * height; ++i) {
        rgba[i * 4] = 12;
        rgba[i * 4 + 1] = 34;
        rgba[i * 4 + 2] = 56;
        rgba[i * 4 + 3] = 255;
    }
    return 1;
}

VLIV_PLUGIN_EXPORT const VlivPluginV1 *vliv_plugin_v1(void) {
    static const VlivPluginV1 plugin = {
        VLIV_PLUGIN_ABI_VERSION, "Test fixture", accepts, open_image, close_image,
        level_count, level_size, read_region
    };
    return &plugin;
}
