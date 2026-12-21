/*
 * Root-only BB10 touch injector (tests only).
 * Usage: bb10-tap <x> <y>
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <screen/screen.h>

static int make_context(screen_context_t* context, screen_display_t* display)
{
    if (screen_create_context(context, SCREEN_WINDOW_MANAGER_CONTEXT) != 0)
        return -1;
    int count = 0;
    if (screen_get_context_property_iv(*context, SCREEN_PROPERTY_DISPLAY_COUNT, &count) != 0 || count <= 0)
        return -1;
    screen_display_t* displays = calloc((size_t)count, sizeof(screen_display_t));
    if (!displays || screen_get_context_property_pv(*context, SCREEN_PROPERTY_DISPLAYS,
            (void**)displays) != 0) {
        free(displays);
        return -1;
    }
    *display = displays[0];
    free(displays);
    return 0;
}

int main(int argc, char** argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: %s x y\n", argv[0]);
        return 2;
    }
    int position[2] = { atoi(argv[1]), atoi(argv[2]) };

    screen_context_t context = NULL;
    screen_display_t display = NULL;
    if (make_context(&context, &display) != 0) {
        fprintf(stderr, "tap: context failed: %s\n", strerror(errno));
        return 1;
    }

    screen_event_t event = NULL;
    if (screen_create_event(&event) != 0) {
        fprintf(stderr, "tap: event failed: %s\n", strerror(errno));
        screen_destroy_context(context);
        return 1;
    }

    int type = SCREEN_EVENT_MTOUCH_TOUCH;
    int touchId = 0;
    int sequence = 1;
    screen_set_event_property_iv(event, SCREEN_PROPERTY_TYPE, &type);
    screen_set_event_property_iv(event, SCREEN_PROPERTY_POSITION, position);
    screen_set_event_property_iv(event, SCREEN_PROPERTY_TOUCH_ID, &touchId);
    screen_set_event_property_iv(event, SCREEN_PROPERTY_SEQUENCE_ID, &sequence);

    if (screen_inject_event(display, event) != 0) {
        fprintf(stderr, "tap: inject touch failed: %s\n", strerror(errno));
        screen_destroy_event(event);
        screen_destroy_context(context);
        return 1;
    }
    usleep(60000);

    type = SCREEN_EVENT_MTOUCH_RELEASE;
    sequence = 2;
    screen_set_event_property_iv(event, SCREEN_PROPERTY_TYPE, &type);
    screen_set_event_property_iv(event, SCREEN_PROPERTY_SEQUENCE_ID, &sequence);
    if (screen_inject_event(display, event) != 0)
        fprintf(stderr, "tap: inject release failed: %s\n", strerror(errno));

    screen_destroy_event(event);
    screen_destroy_context(context);
    printf("tap: %d,%d\n", position[0], position[1]);
    return 0;
}
