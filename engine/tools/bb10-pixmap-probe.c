/*
 * Cross-process Screen pixmap probe.
 *
 * Usage:
 *   bb10-pixmap-probe hold    - create a pixmap, fill it red, keep running
 *   bb10-pixmap-probe probe   - enumerate pixmaps, blit the first one into a
 *                               window buffer, post and keep the window up
 *   bb10-pixmap-probe local   - create pixmap + window in one process, blit
 *                               and post (control: the blit path itself)
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <screen/screen.h>

static void fill(screen_buffer_t buffer, int red, int green, int blue)
{
    void* pixels = NULL;
    int stride = 0, size[2] = { 0, 0 };
    screen_get_buffer_property_pv(buffer, SCREEN_PROPERTY_POINTER, &pixels);
    screen_get_buffer_property_iv(buffer, SCREEN_PROPERTY_STRIDE, &stride);
    screen_get_buffer_property_iv(buffer, SCREEN_PROPERTY_SIZE, size);
    if (!pixels || stride <= 0)
        return;
    for (int y = 0; y < size[1]; ++y) {
        unsigned char* row = (unsigned char*)pixels + (size_t)y * stride;
        for (int x = 0; x < size[0]; ++x) {
            row[x * 4 + 0] = (unsigned char)red;
            row[x * 4 + 1] = (unsigned char)green;
            row[x * 4 + 2] = (unsigned char)blue;
            row[x * 4 + 3] = 0xff;
        }
    }
}

static screen_buffer_t pixmapBuffer(screen_pixmap_t pixmap)
{
    screen_buffer_t buffer = NULL;
    screen_get_pixmap_property_pv(pixmap, SCREEN_PROPERTY_RENDER_BUFFERS, (void**)&buffer);
    return buffer;
}

static screen_pixmap_t createPixmap(screen_context_t context, int width, int height)
{
    screen_pixmap_t pixmap = NULL;
    if (screen_create_pixmap(&pixmap, context) != 0) {
        printf("pixmap create failed: %s\n", strerror(errno));
        return NULL;
    }
    int usage = SCREEN_USAGE_WRITE | SCREEN_USAGE_READ;
    int format = SCREEN_FORMAT_RGBA8888;
    int size[2] = { width, height };
    screen_set_pixmap_property_iv(pixmap, SCREEN_PROPERTY_USAGE, &usage);
    screen_set_pixmap_property_iv(pixmap, SCREEN_PROPERTY_FORMAT, &format);
    screen_set_pixmap_property_iv(pixmap, SCREEN_PROPERTY_SIZE, size);
    if (screen_create_pixmap_buffer(pixmap) != 0) {
        printf("pixmap buffer failed: %s\n", strerror(errno));
        return NULL;
    }
    return pixmap;
}

static void scanCombinations(screen_context_t context)
{
    static const int formats[] = { SCREEN_FORMAT_RGBA8888, SCREEN_FORMAT_RGBX8888, 0 };
    static const int usages[] = { 0, SCREEN_USAGE_WRITE, SCREEN_USAGE_WRITE | SCREEN_USAGE_READ,
        SCREEN_USAGE_OPENGL_ES2, SCREEN_USAGE_NATIVE, SCREEN_USAGE_WRITE | SCREEN_USAGE_OPENGL_ES2 };
    for (int f = 0; formats[f]; ++f) {
        for (size_t u = 0; u < sizeof usages / sizeof usages[0]; ++u) {
            screen_pixmap_t pixmap = NULL;
            if (screen_create_pixmap(&pixmap, context) != 0)
                continue;
            int size[2] = { 720, 720 };
            int format = formats[f];
            screen_set_pixmap_property_iv(pixmap, SCREEN_PROPERTY_SIZE, size);
            screen_set_pixmap_property_iv(pixmap, SCREEN_PROPERTY_FORMAT, &format);
            if (usages[u]) {
                int usage = usages[u];
                screen_set_pixmap_property_iv(pixmap, SCREEN_PROPERTY_USAGE, &usage);
            }
            int rc = screen_create_pixmap_buffer(pixmap);
            printf("format=%d usage=%#x rc=%d errno=%d\n", format, usages[u], rc, rc ? errno : 0);
            screen_destroy_pixmap(pixmap);
            if (!rc)
                return;
        }
    }
}

int main(int argc, char** argv)
{
    const char* mode = argc > 1 ? argv[1] : "local";
    screen_context_t context = NULL;
    if (screen_create_context(&context, SCREEN_APPLICATION_CONTEXT) != 0) {
        printf("context failed: %s\n", strerror(errno));
        return 1;
    }

    if (!strcmp(mode, "scan")) {
        scanCombinations(context);
        return 0;
    }

    if (!strcmp(mode, "hold")) {
        screen_pixmap_t pixmap = createPixmap(context, 720, 720);
        if (!pixmap)
            return 1;
        screen_buffer_t buffer = pixmapBuffer(pixmap);
        fill(buffer, 255, 0, 0);
        printf("holding pixmap %p buffer %p\n", pixmap, buffer);
        fflush(stdout);
        for (;;)
            sleep(60);
    }

    if (!strcmp(mode, "probe")) {
        int count = 0;
        screen_get_context_property_iv(context, SCREEN_PROPERTY_PIXMAP_COUNT, &count);
        printf("pixmaps visible: %d\n", count);
        if (count <= 0)
            return 1;
        screen_pixmap_t* pixmaps = calloc((size_t)count, sizeof(screen_pixmap_t));
        screen_get_context_property_pv(context, SCREEN_PROPERTY_PIXMAPS, (void**)pixmaps);
        screen_buffer_t source = pixmapBuffer(pixmaps[0]);
        printf("first pixmap %p buffer %p\n", pixmaps[0], source);
        free(pixmaps);

        screen_window_t window = NULL;
        screen_create_window(&window, context);
        int size[2] = { 720, 720 };
        int format = SCREEN_FORMAT_RGBA8888;
        int usage = SCREEN_USAGE_WRITE | SCREEN_USAGE_READ;
        screen_set_window_property_iv(window, SCREEN_PROPERTY_SIZE, size);
        screen_set_window_property_iv(window, SCREEN_PROPERTY_FORMAT, &format);
        screen_set_window_property_iv(window, SCREEN_PROPERTY_USAGE, &usage);
        screen_create_window_buffers(window, 1);
        screen_buffer_t target = NULL;
        screen_get_window_property_pv(window, SCREEN_PROPERTY_RENDER_BUFFERS, (void**)&target);
        int attribs[] = { SCREEN_BLIT_END };
        int rc = screen_blit(context, target, source, attribs);
        void* tp = NULL;
        screen_get_buffer_property_pv(target, SCREEN_PROPERTY_POINTER, &tp);
        unsigned char* t = (unsigned char*)tp;
        printf("blit rc=%d errno=%d target pixel=%d,%d,%d\n", rc, rc ? errno : 0, t ? t[0] : -1, t ? t[1] : -1, t ? t[2] : -1);
        int dirty[4] = { 0, 0, 720, 720 };
        screen_post_window(window, target, 1, dirty, 0);
        int visible = 1;
        screen_set_window_property_iv(window, SCREEN_PROPERTY_VISIBLE, &visible);
        for (;;)
            sleep(60);
    }

    /* local control: pixmap and window in one process */
    screen_pixmap_t pixmap = createPixmap(context, 720, 720);
    if (!pixmap)
        return 1;
    screen_buffer_t source = pixmapBuffer(pixmap);
    fill(source, 0, 255, 0);
    screen_window_t window = NULL;
    screen_create_window(&window, context);
    int size[2] = { 720, 720 };
    int format = SCREEN_FORMAT_RGBA8888;
    int usage = SCREEN_USAGE_WRITE | SCREEN_USAGE_READ;
    screen_set_window_property_iv(window, SCREEN_PROPERTY_SIZE, size);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_FORMAT, &format);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_USAGE, &usage);
    screen_create_window_buffers(window, 1);
    screen_buffer_t target = NULL;
    screen_get_window_property_pv(window, SCREEN_PROPERTY_RENDER_BUFFERS, (void**)&target);
    int attribs[] = { SCREEN_BLIT_END };
    int rc = screen_blit(context, target, source, attribs);
    void* tp = NULL;
    screen_get_buffer_property_pv(target, SCREEN_PROPERTY_POINTER, &tp);
    unsigned char* t = (unsigned char*)tp;
    printf("local blit rc=%d errno=%d target pixel=%d,%d,%d\n", rc, rc ? errno : 0, t ? t[0] : -1, t ? t[1] : -1, t ? t[2] : -1);
    int dirty[4] = { 0, 0, 720, 720 };
    screen_post_window(window, target, 1, dirty, 0);
    int visible = 1;
    screen_set_window_property_iv(window, SCREEN_PROPERTY_VISIBLE, &visible);
    for (;;)
        sleep(60);
}
