/*
 * Root-only BB10 slow swipe injector (tests only).
 * Usage: bb10-swipe-slow <x1> <y1> <x2> <y2> [duration-ms]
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

static void send(screen_display_t display, screen_event_t event, int type, int x, int y,
    int touchId, int sequence)
{
    int position[2] = { x, y };
    screen_set_event_property_iv(event, SCREEN_PROPERTY_TYPE, &type);
    screen_set_event_property_iv(event, SCREEN_PROPERTY_POSITION, position);
    screen_set_event_property_iv(event, SCREEN_PROPERTY_TOUCH_ID, &touchId);
    screen_set_event_property_iv(event, SCREEN_PROPERTY_SEQUENCE_ID, &sequence);
    int rc = screen_inject_event(display, event);
    if (rc != 0)
        fprintf(stderr, "swipe-slow: send type=%d failed: %s\n", type, strerror(errno));
}

int main(int argc, char** argv)
{
    if (argc < 5) {
        fprintf(stderr, "usage: %s x1 y1 x2 y2 [duration-ms]\n", argv[0]);
        return 2;
    }
    int x1 = atoi(argv[1]), y1 = atoi(argv[2]);
    int x2 = atoi(argv[3]), y2 = atoi(argv[4]);
    int duration = argc > 5 ? atoi(argv[5]) : 600;
    int steps = duration / 20;
    if (steps < 2)
        steps = 2;

    screen_context_t context = NULL;
    screen_display_t display = NULL;
    if (make_context(&context, &display) != 0) {
        fprintf(stderr, "swipe-slow: context failed: %s\n", strerror(errno));
        return 1;
    }
    screen_event_t event = NULL;
    if (screen_create_event(&event) != 0) {
        fprintf(stderr, "swipe-slow: event failed: %s\n", strerror(errno));
        screen_destroy_context(context);
        return 1;
    }

    int touchId = 0, sequence = 1;
    send(display, event, SCREEN_EVENT_MTOUCH_TOUCH, x1, y1, touchId, sequence++);
    usleep(40000);
    for (int step = 1; step <= steps; ++step) {
        int x = x1 + (x2 - x1) * step / steps;
        int y = y1 + (y2 - y1) * step / steps;
        send(display, event, SCREEN_EVENT_MTOUCH_MOVE, x, y, touchId, sequence++);
        usleep(20000);
    }
    send(display, event, SCREEN_EVENT_MTOUCH_RELEASE, x2, y2, touchId, sequence++);

    screen_destroy_event(event);
    screen_destroy_context(context);
    printf("swipe-slow: %d,%d -> %d,%d (%dms)\n", x1, y1, x2, y2, duration);
    return 0;
}
