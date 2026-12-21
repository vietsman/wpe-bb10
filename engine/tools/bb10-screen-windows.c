/*
 * Root-only BB10 Screen window inventory.
 *
 * Uses a display-manager context to list every window group and window with
 * the properties that decide what is on screen: owner, position, size,
 * visibility, z-order, sensitivity and class.
 *
 * Usage: bb10-screen-windows
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <screen/screen.h>

static const char* group_name(screen_group_t group)
{
    static char name[256];
    name[0] = 0;
    if (screen_get_group_property_cv(group, SCREEN_PROPERTY_NAME, sizeof name, name) != 0)
        snprintf(name, sizeof name, "<unknown>");
    return name;
}

int main(void)
{
    screen_context_t context = NULL;
    screen_display_t display = NULL;

    if (screen_create_context(&context, SCREEN_DISPLAY_MANAGER_CONTEXT) != 0) {
        fprintf(stderr, "windows: display-manager context failed: %s\n", strerror(errno));
        return 1;
    }

    int displayCount = 0;
    if (screen_get_context_property_iv(context, SCREEN_PROPERTY_DISPLAY_COUNT, &displayCount) != 0
        || displayCount <= 0) {
        fprintf(stderr, "windows: no displays\n");
        screen_destroy_context(context);
        return 1;
    }

    int contextWindowCount = -1;
    int rcWindows = screen_get_context_property_iv(context, SCREEN_PROPERTY_WINDOW_COUNT, &contextWindowCount);
    fprintf(stderr, "windows: context window count rc=%d errno=%d count=%d\n",
        rcWindows, errno, contextWindowCount);
    if (rcWindows == 0 && contextWindowCount > 0) {
        screen_window_t* contextWindows = calloc((size_t)contextWindowCount, sizeof(screen_window_t));
        if (contextWindows && screen_get_context_property_pv(context, SCREEN_PROPERTY_WINDOWS,
                (void**)contextWindows) == 0) {
            for (int w = 0; w < contextWindowCount; ++w) {
                char id[128] = "";
                int owner = -1, position[2] = { 0, 0 }, size2[2] = { 0, 0 };
                int vis = -1, zorder = 0;
                screen_get_window_property_cv(contextWindows[w], SCREEN_PROPERTY_ID_STRING, sizeof id, id);
                screen_get_window_property_iv(contextWindows[w], SCREEN_PROPERTY_OWNER_PID, &owner);
                screen_get_window_property_iv(contextWindows[w], SCREEN_PROPERTY_POSITION, position);
                screen_get_window_property_iv(contextWindows[w], SCREEN_PROPERTY_SIZE, size2);
                screen_get_window_property_iv(contextWindows[w], SCREEN_PROPERTY_VISIBLE, &vis);
                screen_get_window_property_iv(contextWindows[w], SCREEN_PROPERTY_ZORDER, &zorder);
                printf("  ctxwin %p id='%s' pid=%d pos=%d,%d size=%dx%d visible=%d z=%d\n",
                    (void*)contextWindows[w], id, owner, position[0], position[1],
                    size2[0], size2[1], vis, zorder);
            }
        }
        free(contextWindows);
    }
    screen_display_t* displays = calloc((size_t)displayCount, sizeof(screen_display_t));
    if (!displays || screen_get_context_property_pv(context, SCREEN_PROPERTY_DISPLAYS,
            (void**)displays) != 0) {
        fprintf(stderr, "windows: cannot get displays\n");
        free(displays);
        screen_destroy_context(context);
        return 1;
    }
    display = displays[0];
    free(displays);

    int groupCount = 0;
    int contextGroups = screen_get_context_property_iv(context, SCREEN_PROPERTY_GROUP_COUNT, &groupCount);
    fprintf(stderr, "windows: context group count rc=%d errno=%d count=%d\n",
        contextGroups, errno, groupCount);
    int displayGroupCount = 0;
    int rcDisplay = screen_get_display_property_iv(display, SCREEN_PROPERTY_GROUP_COUNT, &displayGroupCount);
    fprintf(stderr, "windows: display group count rc=%d errno=%d count=%d\n",
        rcDisplay, errno, displayGroupCount);

    int useContext = contextGroups == 0 && groupCount > 0;
    if (!useContext)
        groupCount = displayGroupCount;
    if (groupCount <= 0) {
        fprintf(stderr, "windows: no groups\n");
        screen_destroy_context(context);
        return 1;
    }

    screen_group_t* groups = calloc((size_t)groupCount, sizeof(screen_group_t));
    if (!groups || (useContext
            ? screen_get_context_property_pv(context, SCREEN_PROPERTY_GROUPS, (void**)groups)
            : screen_get_display_property_pv(display, SCREEN_PROPERTY_GROUPS, (void**)groups)) != 0) {
        fprintf(stderr, "windows: cannot get groups\n");
        free(groups);
        screen_destroy_context(context);
        return 1;
    }

    for (int g = 0; g < groupCount; ++g) {
        int windowCount = 0;
        if (screen_get_group_property_iv(groups[g], SCREEN_PROPERTY_WINDOW_COUNT, &windowCount) != 0)
            continue;
        screen_window_t* windows = windowCount > 0
            ? calloc((size_t)windowCount, sizeof(screen_window_t)) : NULL;
        if (windows && screen_get_group_property_pv(groups[g], SCREEN_PROPERTY_WINDOWS,
                (void**)windows) != 0) {
            free(windows);
            continue;
        }

        printf("group %d '%s' windows=%d\n", g, group_name(groups[g]), windowCount);
        for (int w = 0; w < windowCount; ++w) {
            char id[128] = "";
            char cls[128] = "";
            int owner = -1, position[2] = { 0, 0 }, size[2] = { 0, 0 };
            int bufferSize[2] = { 0, 0 };
            int visible = -1, zorder = 0, sensitivity = -1, format = 0, usage = 0;
            screen_get_window_property_cv(windows[w], SCREEN_PROPERTY_ID_STRING,
                sizeof id, id);
            screen_get_window_property_cv(windows[w], SCREEN_PROPERTY_CLASS,
                sizeof cls, cls);
            screen_get_window_property_iv(windows[w], SCREEN_PROPERTY_OWNER_PID, &owner);
            screen_get_window_property_iv(windows[w], SCREEN_PROPERTY_POSITION, position);
            screen_get_window_property_iv(windows[w], SCREEN_PROPERTY_SIZE, size);
            screen_get_window_property_iv(windows[w], SCREEN_PROPERTY_BUFFER_SIZE, bufferSize);
            screen_get_window_property_iv(windows[w], SCREEN_PROPERTY_VISIBLE, &visible);
            screen_get_window_property_iv(windows[w], SCREEN_PROPERTY_ZORDER, &zorder);
            screen_get_window_property_iv(windows[w], SCREEN_PROPERTY_SENSITIVITY, &sensitivity);
            screen_get_window_property_iv(windows[w], SCREEN_PROPERTY_FORMAT, &format);
            screen_get_window_property_iv(windows[w], SCREEN_PROPERTY_USAGE, &usage);
            printf("  win %p id='%s' class='%s' pid=%d pos=%d,%d size=%dx%d buf=%dx%d"
                   " visible=%d z=%d sens=%d format=%d usage=0x%x\n",
                (void*)windows[w], id, cls, owner, position[0], position[1],
                size[0], size[1], bufferSize[0], bufferSize[1], visible, zorder,
                sensitivity, format, usage);
        }
        free(windows);
    }

    free(groups);
    screen_destroy_context(context);
    return 0;
}
