/*
 * Root-only BB10 screenshot utility.
 *
 * Uses a Screen display-manager context and screen_read_display() to capture
 * the composited panel (all windows, z-order included) into a PPM file.
 *
 * Usage: bb10-screenshot /path/out.ppm
 *
 * Build: scripts/build-screenshot.sh
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <screen/screen.h>

static int write_ppm(const char* path, const unsigned char* pixels, int width,
    int height, int stride, int bpp)
{
    FILE* file = fopen(path, "wb");
    if (!file) {
        fprintf(stderr, "screenshot: cannot open %s: %s\n", path, strerror(errno));
        return -1;
    }
    fprintf(file, "P6\n%d %d\n255\n", width, height);
    for (int y = 0; y < height; ++y) {
        const unsigned char* row = pixels + (size_t)y * stride;
        for (int x = 0; x < width; ++x) {
            const unsigned char* p = row + (size_t)x * bpp;
            /* Screen is little-endian RGBA/BGRA; PPM wants RGB. */
            unsigned char rgb[3] = { p[2], p[1], p[0] };
            fwrite(rgb, 1, 3, file);
        }
    }
    fclose(file);
    return 0;
}

int main(int argc, char** argv)
{
    const char* path = argc > 1 ? argv[1] : "/tmp/bb10-screenshot.ppm";
    screen_context_t context = NULL;
    screen_display_t display = NULL;
    screen_pixmap_t pixmap = NULL;
    screen_buffer_t buffer = NULL;
    void* pixels = NULL;
    int stride = 0;
    int size[2] = { 0, 0 };
    int format = SCREEN_FORMAT_RGBA8888;
    int usage = SCREEN_USAGE_READ | SCREEN_USAGE_WRITE | SCREEN_USAGE_NATIVE;
    int bpp = 4;
    int rc = 1;

    if (screen_create_context(&context, SCREEN_DISPLAY_MANAGER_CONTEXT) != 0) {
        fprintf(stderr, "screenshot: display-manager context failed: %s\n", strerror(errno));
        goto done;
    }

    int displayCount = 0;
    if (screen_get_context_property_iv(context, SCREEN_PROPERTY_DISPLAY_COUNT, &displayCount) != 0
        || displayCount <= 0) {
        fprintf(stderr, "screenshot: no displays\n");
        goto done;
    }

    screen_display_t* displays = calloc((size_t)displayCount, sizeof(screen_display_t));
    if (!displays || screen_get_context_property_pv(context, SCREEN_PROPERTY_DISPLAYS,
            (void**)displays) != 0) {
        fprintf(stderr, "screenshot: cannot get display list\n");
        free(displays);
        goto done;
    }
    display = displays[0];
    free(displays);

    if (screen_get_display_property_iv(display, SCREEN_PROPERTY_SIZE, size) != 0
        || size[0] <= 0 || size[1] <= 0) {
        fprintf(stderr, "screenshot: cannot get display size\n");
        goto done;
    }

    if (screen_create_pixmap(&pixmap, context) != 0) {
        fprintf(stderr, "screenshot: create pixmap failed: %s\n", strerror(errno));
        goto done;
    }
    screen_set_pixmap_property_iv(pixmap, SCREEN_PROPERTY_FORMAT, &format);
    screen_set_pixmap_property_iv(pixmap, SCREEN_PROPERTY_USAGE, &usage);
    screen_set_pixmap_property_iv(pixmap, SCREEN_PROPERTY_BUFFER_SIZE, size);

    if (screen_create_pixmap_buffer(pixmap) != 0) {
        fprintf(stderr, "screenshot: create pixmap buffer failed: %s\n", strerror(errno));
        goto done;
    }

    if (screen_get_pixmap_property_pv(pixmap, SCREEN_PROPERTY_RENDER_BUFFERS, (void**)&buffer) != 0
        || !buffer) {
        fprintf(stderr, "screenshot: no pixmap buffer: %s\n", strerror(errno));
        goto done;
    }
    screen_get_buffer_property_pv(buffer, SCREEN_PROPERTY_POINTER, &pixels);
    screen_get_buffer_property_iv(buffer, SCREEN_PROPERTY_STRIDE, &stride);
    screen_get_buffer_property_iv(buffer, SCREEN_PROPERTY_FORMAT, &format);
    if (format == SCREEN_FORMAT_RGBX8888 || format == SCREEN_FORMAT_RGBA8888)
        bpp = 4;
    if (!pixels || stride <= 0) {
        fprintf(stderr, "screenshot: no pixels\n");
        goto done;
    }

    if (screen_read_display(display, buffer, 0, NULL, 0) != 0) {
        fprintf(stderr, "screenshot: screen_read_display failed: %s\n", strerror(errno));
        goto done;
    }

    if (write_ppm(path, pixels, size[0], size[1], stride, bpp) != 0)
        goto done;

    printf("screenshot: %s (%dx%d)\n", path, size[0], size[1]);
    rc = 0;

done:
    if (pixmap)
        screen_destroy_pixmap(pixmap);
    if (context)
        screen_destroy_context(context);
    return rc;
}
