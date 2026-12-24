/*
 * Own a BB10 Screen window group and stay alive, for engine testing.
 *
 * Usage: bb10-group-hold [group-name]
 *
 * Creates an application window in the named group, fills it gray and holds
 * the group open until killed.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <screen/screen.h>

int main(int argc, char** argv)
{
    const char* group = argc > 1 ? argv[1] : "bbtestgroup";
    screen_context_t context = NULL;
    if (screen_create_context(&context, SCREEN_APPLICATION_CONTEXT) != 0) {
        fprintf(stderr, "group-hold: context failed: %s\n", strerror(errno));
        return 1;
    }
    screen_window_t window = NULL;
    if (screen_create_window_type(&window, context, SCREEN_APPLICATION_WINDOW) != 0) {
        fprintf(stderr, "group-hold: window failed: %s\n", strerror(errno));
        return 1;
    }
    if (screen_create_window_group(window, group) != 0)
        fprintf(stderr, "group-hold: create group '%s' failed: %s\n", group, strerror(errno));

    int size[2] = { 720, 720 };
    int format = SCREEN_FORMAT_RGBA8888;
    int usage = SCREEN_USAGE_WRITE;
    screen_set_window_property_iv(window, SCREEN_PROPERTY_SIZE, size);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_FORMAT, &format);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_USAGE, &usage);
    int sizeReadback[2] = { 0, 0 };
    screen_get_window_property_iv(window, SCREEN_PROPERTY_SIZE, sizeReadback);
    printf("group-hold: requested %dx%d, window reports %dx%d\n", size[0], size[1], sizeReadback[0], sizeReadback[1]);
    screen_create_window_buffers(window, 1);

    screen_buffer_t buffer = NULL;
    screen_get_window_property_pv(window, SCREEN_PROPERTY_RENDER_BUFFERS, (void**)&buffer);
    void* pixels = NULL;
    int stride = 0;
    screen_get_buffer_property_pv(buffer, SCREEN_PROPERTY_POINTER, &pixels);
    screen_get_buffer_property_iv(buffer, SCREEN_PROPERTY_STRIDE, &stride);
    if (pixels && stride > 0)
        memset(pixels, 0x40, (size_t)stride * (size_t)size[1]);
    int dirty[4] = { 0, 0, size[0], size[1] };
    screen_post_window(window, buffer, 1, dirty, 0);

    int visible = getenv("BB10_HOLDER_HIDDEN") ? 0 : 1;
    screen_set_window_property_iv(window, SCREEN_PROPERTY_VISIBLE, &visible);
    printf("group-hold: holding '%s'\n", group);
    fflush(stdout);
    for (;;)
        sleep(3600);
    return 0;
}
