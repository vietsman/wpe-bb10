/*
 * List every Screen window in a named window group.
 *
 * Usage: bb10-group-windows <group-name>
 *
 * Joins the group with a temporary child window to obtain the group handle,
 * then prints each window's owner, id, class, position, size, visibility and
 * z-order.  The temporary window is hidden and destroyed at exit.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <screen/screen.h>

int main(int argc, char** argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s <group-name>\n", argv[0]);
        return 2;
    }

    screen_context_t context = NULL;
    screen_window_t probe = NULL;
    if (screen_create_context(&context, SCREEN_APPLICATION_CONTEXT) != 0) {
        fprintf(stderr, "group-windows: context failed: %s\n", strerror(errno));
        return 1;
    }
    if (screen_create_window_type(&probe, context, SCREEN_CHILD_WINDOW) != 0) {
        fprintf(stderr, "group-windows: probe window failed: %s\n", strerror(errno));
        screen_destroy_context(context);
        return 1;
    }
    int visible = 0;
    screen_set_window_property_iv(probe, SCREEN_PROPERTY_VISIBLE, &visible);
    int size[2] = { 1, 1 };
    screen_set_window_property_iv(probe, SCREEN_PROPERTY_SIZE, size);
    if (screen_join_window_group(probe, argv[1]) != 0) {
        fprintf(stderr, "group-windows: join '%s' failed: %s\n", argv[1], strerror(errno));
        screen_destroy_window(probe);
        screen_destroy_context(context);
        return 1;
    }

    screen_group_t group = NULL;
    if (screen_get_window_property_pv(probe, SCREEN_PROPERTY_GROUP, (void**)&group) != 0
        || !group) {
        fprintf(stderr, "group-windows: no group handle: %s\n", strerror(errno));
        screen_destroy_window(probe);
        screen_destroy_context(context);
        return 1;
    }

    int count = 0;
    if (screen_get_group_property_iv(group, SCREEN_PROPERTY_WINDOW_COUNT, &count) != 0) {
        fprintf(stderr, "group-windows: window count failed: %s\n", strerror(errno));
        count = 0;
    }

    screen_window_t* windows = count > 0
        ? calloc((size_t)count, sizeof(screen_window_t)) : NULL;
    if (windows && screen_get_group_property_pv(group, SCREEN_PROPERTY_WINDOWS,
            (void**)windows) != 0) {
        fprintf(stderr, "group-windows: window list failed: %s\n", strerror(errno));
        free(windows);
        windows = NULL;
    }

    printf("group '%s' windows=%d\n", argv[1], count);
    for (int i = 0; i < count; ++i) {
        char id[128] = "";
        char cls[128] = "";
        int owner = -1, position[2] = { 0, 0 }, size2[2] = { 0, 0 };
        int bufferSize[2] = { 0, 0 };
        int vis = -1, zorder = 0, sensitivity = -1, format = 0, usage = 0;
        screen_get_window_property_cv(windows[i], SCREEN_PROPERTY_ID_STRING, sizeof id, id);
        screen_get_window_property_cv(windows[i], SCREEN_PROPERTY_CLASS, sizeof cls, cls);
        screen_get_window_property_iv(windows[i], SCREEN_PROPERTY_OWNER_PID, &owner);
        screen_get_window_property_iv(windows[i], SCREEN_PROPERTY_POSITION, position);
        screen_get_window_property_iv(windows[i], SCREEN_PROPERTY_SIZE, size2);
        screen_get_window_property_iv(windows[i], SCREEN_PROPERTY_BUFFER_SIZE, bufferSize);
        screen_get_window_property_iv(windows[i], SCREEN_PROPERTY_VISIBLE, &vis);
        screen_get_window_property_iv(windows[i], SCREEN_PROPERTY_ZORDER, &zorder);
        screen_get_window_property_iv(windows[i], SCREEN_PROPERTY_SENSITIVITY, &sensitivity);
        screen_get_window_property_iv(windows[i], SCREEN_PROPERTY_FORMAT, &format);
        screen_get_window_property_iv(windows[i], SCREEN_PROPERTY_USAGE, &usage);
        printf("  win %p id='%s' class='%s' pid=%d pos=%d,%d size=%dx%d buf=%dx%d"
               " visible=%d z=%d sens=%d format=%d usage=0x%x\n",
            (void*)windows[i], id, cls, owner, position[0], position[1],
            size2[0], size2[1], bufferSize[0], bufferSize[1], vis, zorder,
            sensitivity, format, usage);
    }

    free(windows);
    screen_destroy_window(probe);
    screen_destroy_context(context);
    return 0;
}
