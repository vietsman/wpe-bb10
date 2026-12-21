/*
 * Root-only BB10 window inventory through a window-manager context.
 * Usage: bb10-wm-windows [owner-pid-filter]
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <screen/screen.h>

int main(int argc, char** argv)
{
    int filter = argc > 1 ? atoi(argv[1]) : -1;
    screen_context_t context = NULL;
    if (screen_create_context(&context, SCREEN_WINDOW_MANAGER_CONTEXT) != 0) {
        fprintf(stderr, "wm-windows: context failed: %s\n", strerror(errno));
        return 1;
    }
    int windows = 0;
    if (screen_get_context_property_iv(context, SCREEN_PROPERTY_WINDOW_COUNT, &windows) != 0
        || windows <= 0) {
        fprintf(stderr, "wm-windows: no windows\n");
        return 1;
    }
    screen_window_t* list = calloc((size_t)windows, sizeof(screen_window_t));
    if (screen_get_context_property_pv(context, SCREEN_PROPERTY_WINDOWS, (void**)list) != 0) {
        fprintf(stderr, "wm-windows: window list failed: %s\n", strerror(errno));
        return 1;
    }
    printf("windows=%d\n", windows);
    for (int i = 0; i < windows; ++i) {
        int owner = -1, position[2] = { 0, 0 }, size[2] = { 0, 0 };
        int visible = -1, sensitivity = -1, zorder = 0;
        char group[256] = "", id[128] = "", klass[64] = "";
        screen_get_window_property_iv(list[i], SCREEN_PROPERTY_OWNER_PID, &owner);
        if (filter >= 0 && owner != filter)
            continue;
        screen_get_window_property_iv(list[i], SCREEN_PROPERTY_POSITION, position);
        screen_get_window_property_iv(list[i], SCREEN_PROPERTY_SIZE, size);
        screen_get_window_property_iv(list[i], SCREEN_PROPERTY_VISIBLE, &visible);
        screen_get_window_property_iv(list[i], SCREEN_PROPERTY_SENSITIVITY, &sensitivity);
        screen_get_window_property_iv(list[i], SCREEN_PROPERTY_ZORDER, &zorder);
        screen_get_window_property_cv(list[i], SCREEN_PROPERTY_GROUP, sizeof group, group);
        screen_get_window_property_cv(list[i], SCREEN_PROPERTY_ID_STRING, sizeof id, id);
        screen_get_window_property_cv(list[i], SCREEN_PROPERTY_CLASS, sizeof klass, klass);
        printf("win=%p pid=%d pos=%d,%d size=%dx%d vis=%d sens=%d z=%d class=%s group=%s id=%s\n",
            (void*)list[i], owner,
            position[0], position[1], size[0], size[1], visible, sensitivity, zorder,
            klass, group, id);
    }
    free(list);
    screen_destroy_context(context);
    return 0;
}
