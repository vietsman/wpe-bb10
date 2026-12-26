/*
 * Minimal touch-session probe: creates a fullscreen app window and logs
 * every touch event the session receives.  Usage: bb10-touch-test [seconds]
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <bps/bps.h>
#include <bps/navigator.h>
#include <bps/screen.h>
#include <screen/screen.h>

int main(int argc, char** argv)
{
    int seconds = argc > 1 ? atoi(argv[1]) : 15;
    screen_context_t context = NULL;
    screen_window_t window = NULL;
    screen_session_t session = NULL;

    if (screen_create_context(&context, SCREEN_APPLICATION_CONTEXT) != 0) {
        fprintf(stderr, "context failed: %s\n", strerror(errno));
        return 1;
    }
    if (screen_create_window_type(&window, context, SCREEN_APPLICATION_WINDOW) != 0) {
        fprintf(stderr, "window failed: %s\n", strerror(errno));
        return 1;
    }
    if (screen_create_window_group(window, "bbdebugapp") != 0)
        fprintf(stderr, "group: %s\n", strerror(errno));
    int size[2] = { 720, 720 };
    int format = SCREEN_FORMAT_RGBA8888;
    int usage = SCREEN_USAGE_WRITE;
    int zorder = 150;
    int sensitivity = SCREEN_SENSITIVITY_TEST;
    screen_set_window_property_iv(window, SCREEN_PROPERTY_SIZE, size);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_FORMAT, &format);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_USAGE, &usage);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_ZORDER, &zorder);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_SENSITIVITY, &sensitivity);
    screen_create_window_buffers(window, 1);
    screen_buffer_t buffer = NULL;
    screen_get_window_property_pv(window, SCREEN_PROPERTY_RENDER_BUFFERS, (void**)&buffer);
    if (buffer) {
        int attribs[] = { SCREEN_BLIT_COLOR, 0xff202020,
            SCREEN_BLIT_DESTINATION_X, 0, SCREEN_BLIT_DESTINATION_Y, 0,
            SCREEN_BLIT_DESTINATION_WIDTH, 720, SCREEN_BLIT_DESTINATION_HEIGHT, 720,
            SCREEN_BLIT_END };
        screen_fill(context, buffer, attribs);
        int dirty[4] = { 0, 0, 720, 720 };
        screen_post_window(window, buffer, 1, dirty, 0);
    }
    int visible = 1;
    screen_set_window_property_iv(window, SCREEN_PROPERTY_VISIBLE, &visible);

    if (bps_initialize() != BPS_SUCCESS) {
        fprintf(stderr, "bps failed\n");
        return 1;
    }
    navigator_request_events(0);
    int navigatorDomain = navigator_get_domain();
    if (screen_create_session_type(&session, context, SCREEN_EVENT_MTOUCH_TOUCH) == 0) {
        int sessionZOrder = 1;
        screen_set_session_property_iv(session, SCREEN_PROPERTY_ZORDER, &sessionZOrder);
        screen_flush_context(context, 0);
    } else
        fprintf(stderr, "session failed: %s\n", strerror(errno));
    if (screen_request_events(context) != BPS_SUCCESS) {
        fprintf(stderr, "request_events failed\n");
        return 1;
    }
    int screenDomain = screen_get_domain();
    printf("touch-test ready\n");
    fflush(stdout);

    time_t end = time(NULL) + seconds;
    while (time(NULL) < end) {
        bps_event_t* event = NULL;
        int rc = bps_get_event(&event, 100);
        while (rc == BPS_SUCCESS && event) {
            if (bps_event_get_domain(event) == screenDomain
                && bps_event_get_code(event) == BPS_SCREEN_EVENT) {
                screen_event_t screenEvent = screen_event_get_event(event);
                int type = 0;
                screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_TYPE, &type);
                if (type == SCREEN_EVENT_MTOUCH_TOUCH || type == SCREEN_EVENT_MTOUCH_MOVE
                    || type == SCREEN_EVENT_MTOUCH_RELEASE) {
                    int position[2] = { 0, 0 };
                    screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_POSITION, position);
                    printf("touch type=%d %d,%d\n", type, position[0], position[1]);
                    fflush(stdout);
                }
            }
            rc = bps_get_event(&event, 0);
        }
    }
    screen_destroy_window(window);
    screen_destroy_context(context);
    return 0;
}
