/*
 * BB10 platform-owner shell.
 *
 * Creates the application window and window group, owns the Screen touch
 * session, and forwards touch events to the Browser10 engine over UDP
 * ("T kind sequence x y" on 127.0.0.1:8766).
 *
 * Usage: bb10-platform-owner <group> [seconds]
 *
 * This is the minimal model where the app process owns the platform (input,
 * windows) and the engine only renders pages into the group.
 */
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <stdarg.h>

#include <bps/bps.h>
#include <bps/screen.h>
#include <screen/screen.h>

static FILE* ownerLog;
static void ownerLogf(const char* format, ...)
{
    if (!ownerLog)
        ownerLog = fopen("/accounts/1000/shared/misc/bb10-wpe/owner.log", "a");
    if (!ownerLog)
        return;
    va_list args;
    va_start(args, format);
    vfprintf(ownerLog, format, args);
    va_end(args);
    fflush(ownerLog);
}

int main(int argc, char** argv)
{
    const char* group = argc > 1 ? argv[1] : "bbowner5";
    int seconds = argc > 2 ? atoi(argv[2]) : 600;

    screen_context_t context = NULL;
    screen_window_t window = NULL;
    screen_session_t touchSession = NULL;
    int udp = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in destination;
    memset(&destination, 0, sizeof destination);
    destination.sin_family = AF_INET;
    destination.sin_port = htons(8766);
    destination.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    if (screen_create_context(&context, SCREEN_APPLICATION_CONTEXT) != 0) {
        ownerLogf("owner: context failed: %s\n", strerror(errno));
        return 1;
    }
    if (screen_create_window_type(&window, context, SCREEN_APPLICATION_WINDOW) != 0) {
        ownerLogf("owner: window failed: %s\n", strerror(errno));
        return 1;
    }
    if (screen_create_window_group(window, group) != 0) {
        ownerLogf("owner: group '%s' failed: %s\n", group, strerror(errno));
        return 1;
    }

    int size[2] = { 720, 720 };
    int format = SCREEN_FORMAT_RGBA8888;
    int usage = SCREEN_USAGE_WRITE;
    int zorder = 0;
    screen_set_window_property_iv(window, SCREEN_PROPERTY_SIZE, size);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_FORMAT, &format);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_USAGE, &usage);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_ZORDER, &zorder);
    screen_create_window_buffers(window, 1);
    screen_buffer_t buffer = NULL;
    screen_get_window_property_pv(window, SCREEN_PROPERTY_RENDER_BUFFERS, (void**)&buffer);
    void* pixels = NULL;
    int stride = 0;
    screen_get_buffer_property_pv(buffer, SCREEN_PROPERTY_POINTER, &pixels);
    screen_get_buffer_property_iv(buffer, SCREEN_PROPERTY_STRIDE, &stride);
    if (pixels) {
        for (int y = 0; y < 720; ++y) {
            unsigned char* row = (unsigned char*)pixels + (size_t)y * stride;
            for (int x = 0; x < 720; ++x) {
                row[x * 4 + 0] = 0x20;
                row[x * 4 + 1] = 0x80;
                row[x * 4 + 2] = 0x20;
                row[x * 4 + 3] = 0xff;
            }
        }
    }
    int dirty[4] = { 0, 0, 720, 720 };
    screen_post_window(window, buffer, 1, dirty, 0);
    int visible = 1;
    screen_set_window_property_iv(window, SCREEN_PROPERTY_VISIBLE, &visible);
    int focus = 1;
    int focusRc = screen_set_window_property_iv(window, SCREEN_PROPERTY_FOCUS, &focus);
    int focusReadback = -1;
    screen_get_window_property_iv(window, SCREEN_PROPERTY_FOCUS, &focusReadback);
    ownerLogf("owner: focus rc=%d readback=%d\n", focusRc, focusReadback);

    if (bps_initialize() != BPS_SUCCESS) {
        ownerLogf("owner: bps_initialize failed\n");
        return 1;
    }

    if (screen_create_session_type(&touchSession, context, SCREEN_EVENT_MTOUCH_TOUCH) != 0)
        ownerLogf("owner: touch session failed: %s\n", strerror(errno));
    else {
        int sessionZOrder = 1;
        screen_set_session_property_iv(touchSession, SCREEN_PROPERTY_ZORDER, &sessionZOrder);
        screen_flush_context(context, 0);
        ownerLogf("owner: touch session created\n");
    }

    if (screen_request_events(context) != BPS_SUCCESS) {
        ownerLogf("owner: screen_request_events failed: %s\n", strerror(errno));
        return 1;
    }
    const int screenDomain = screen_get_domain();
    ownerLogf("owner: group '%s' ready\n", group);
    fflush(stdout);

    int forwarded = 0;
    time_t deadline = time(NULL) + seconds;
    while (time(NULL) < deadline) {
        bps_event_t* event = NULL;
        if (bps_get_event(&event, 500) != BPS_SUCCESS || !event)
            continue;
        if (bps_event_get_domain(event) != screenDomain || bps_event_get_code(event) != BPS_SCREEN_EVENT)
            continue;
        screen_event_t screenEvent = screen_event_get_event(event);
        int type = 0;
        screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_TYPE, &type);
        if (forwarded < 5)
            ownerLogf("owner: screen event type=%d\n", type);
        if (type != SCREEN_EVENT_MTOUCH_TOUCH && type != SCREEN_EVENT_MTOUCH_MOVE && type != SCREEN_EVENT_MTOUCH_RELEASE)
            continue;
        int position[2] = { 0, 0 };
        int sequence = 0;
        screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_POSITION, position);
        screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_SEQUENCE_ID, &sequence);
        int kind = type == SCREEN_EVENT_MTOUCH_TOUCH ? 0 : (type == SCREEN_EVENT_MTOUCH_MOVE ? 1 : 2);
        char packet[96];
        int length = snprintf(packet, sizeof packet, "T %d %d %d %d", kind, sequence, position[0], position[1]);
        if (udp >= 0 && length > 0)
            sendto(udp, packet, (size_t)length, 0, (struct sockaddr*)&destination, sizeof destination);
        if (forwarded < 5)
            ownerLogf("owner: touch %d %d,%d -> engine\n", kind, position[0], position[1]);
        ++forwarded;
    }
    ownerLogf("owner: done, forwarded %d touches\n", forwarded);
    screen_stop_events(context);
    bps_shutdown();
    if (udp >= 0)
        close(udp);
    return 0;
}
