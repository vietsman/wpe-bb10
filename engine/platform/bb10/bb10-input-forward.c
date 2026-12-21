/*
 * Browser 2026 app-side Screen input forwarder.
 *
 * Loaded into weblauncher with LD_PRELOAD.  It leaves every BPS event intact
 * and, when the app's Screen touch session delivers a multi-touch event,
 * forwards "T kind touch x y" over UDP to the Browser 2026 engine.
 *
 * The stock shell owns the app Screen context and its touch session; a
 * separate engine process cannot receive that context's input.  This shim
 * bridges the stock input to the WPE page view without changing stock input
 * handling.
 *
 * SCREEN_PROPERTY_SEQUENCE_ID is an event sequence, not a touch point.  WPE
 * needs a stable per-finger id for DOWN/MOVE/UP, so use TOUCH_ID.
 */
#include <arpa/inet.h>
#include <dlfcn.h>
#include <netinet/in.h>
#include <pthread.h>
#include <errno.h>

#include <bps/virtualkeyboard.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <sys/stat.h>

#include <bps/bps.h>
#include <bps/screen.h>
#include <screen/screen.h>

typedef int (*bps_get_event_fn)(bps_event_t**, int);
typedef int (*screen_get_event_fn)(screen_context_t, screen_event_t, uint64_t);

static bps_get_event_fn real_bps_get_event;
static screen_get_event_fn real_screen_get_event;
static int input_socket = -1;
static struct sockaddr_in input_address;
static pthread_once_t forwarder_once = PTHREAD_ONCE_INIT;

static void start_keyboard_control(void);

__attribute__((constructor)) static void input_forward_loaded(void)
{
    char path[512] = "/tmp/bb10input-loaded";
    const char* home = getenv("HOME");
    if (home && *home) {
        snprintf(path, sizeof path, "%s/tmp/bb10input-loaded", home);
        char tmp[512];
        snprintf(tmp, sizeof tmp, "%s/tmp", home);
        mkdir(tmp, 0755);
    }
    FILE* marker = fopen(path, "w");
    if (marker) {
        fprintf(marker, "pid=%ld ld_preload=%s\n", (long)getpid(),
            getenv("LD_PRELOAD") ? getenv("LD_PRELOAD") : "");
        fclose(marker);
    }
    fprintf(stderr, "bb10input: library loaded\n");
    start_keyboard_control();
}

static void forwarder_init(void)
{
    real_bps_get_event = (bps_get_event_fn)dlsym(RTLD_NEXT, "bps_get_event");
    real_screen_get_event = (screen_get_event_fn)dlsym(RTLD_NEXT, "screen_get_event");
    if (!real_bps_get_event && !real_screen_get_event)
        return;

    const char* port_text = getenv("BB10_INPUT_PORT");
    int port = port_text ? atoi(port_text) : 8766;
    input_socket = socket(AF_INET, SOCK_DGRAM, 0);
    if (input_socket < 0)
        return;
    memset(&input_address, 0, sizeof input_address);
    input_address.sin_family = AF_INET;
    input_address.sin_port = htons((unsigned short)port);
    input_address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    fprintf(stderr, "bb10input: forwarding touch to 127.0.0.1:%d\n", port);
}

static int debug_seen;

static void forward_screen_event(screen_event_t screenEvent)
{
    if (!screenEvent || input_socket < 0)
        return;
    int type = 0;
    if (screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_TYPE, &type) != 0)
        return;
    if (debug_seen < 40) {
        ++debug_seen;
        int p[2] = { 0, 0 };
        screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_POSITION, p);
        FILE* f = fopen("/tmp/bb10input-last", "w");
        if (f) { fprintf(f, "type=%d x=%d y=%d n=%d\n", type, p[0], p[1], debug_seen); fclose(f); }
    }
    if (type == SCREEN_EVENT_POINTER) {
        int position[2] = { 0, 0 }, buttons = 0, mods = 0;
        screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_POSITION, position);
        screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_BUTTONS, &buttons);
        screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_MODIFIERS, &mods);
        char pointerPacket[96];
        int pointerLength = snprintf(pointerPacket, sizeof pointerPacket, "P %d %d %d %d",
            buttons, position[0], position[1], mods);
        if (pointerLength > 0)
            sendto(input_socket, pointerPacket, (size_t)pointerLength, 0,
                (struct sockaddr*)&input_address, sizeof input_address);
        return;
    }
    if (type == SCREEN_EVENT_KEYBOARD) {
        int flags = 0, sym = 0, cap = 0, scan = 0, mods = 0;
        screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_KEY_FLAGS, &flags);
        screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_KEY_SYM, &sym);
        screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_KEY_CAP, &cap);
        screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_KEY_SCAN, &scan);
        screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_KEY_MODIFIERS, &mods);
        char keyPacket[96];
        int keyLength = snprintf(keyPacket, sizeof keyPacket, "K %d %d %d %d",
            (flags & SCREEN_FLAG_KEY_DOWN) ? 1 : 0, scan, sym ? sym : cap, mods);
        if (keyLength > 0)
            sendto(input_socket, keyPacket, (size_t)keyLength, 0,
                (struct sockaddr*)&input_address, sizeof input_address);
        return;
    }
    if (type != SCREEN_EVENT_MTOUCH_TOUCH && type != SCREEN_EVENT_MTOUCH_MOVE
        && type != SCREEN_EVENT_MTOUCH_RELEASE && type != SCREEN_EVENT_MTOUCH_PRETOUCH)
        return;

    int position[2] = { 0, 0 };
    int touchId = -1;
    int sequence = 0;
    screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_POSITION, position);
    if (screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_TOUCH_ID, &touchId) != 0
        || touchId < 0) {
        if (screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_SEQUENCE_ID, &sequence) == 0)
            touchId = sequence;
        else
            touchId = 0;
    }

    int kind = type == SCREEN_EVENT_MTOUCH_TOUCH ? 0
        : (type == SCREEN_EVENT_MTOUCH_MOVE ? 1 : 2);
    static int marked = 0;
    if (!marked) {
        marked = 1;
        FILE* marker = fopen("/tmp/bb10input-touch", "w");
        if (marker) {
            fprintf(marker, "kind=%d touch=%d x=%d y=%d\n", kind, touchId,
                position[0], position[1]);
            fclose(marker);
        }
    }
    if (type == SCREEN_EVENT_MTOUCH_PRETOUCH)
        return;
    char packet[96];
    int length = snprintf(packet, sizeof packet, "T %d %d %d %d",
        kind, touchId, position[0], position[1]);
    if (length > 0)
        sendto(input_socket, packet, (size_t)length, 0,
            (struct sockaddr*)&input_address, sizeof input_address);
}

static void marker_once(const char* path, const char* text)
{
    static int seenScreen, seenBps;
    if ((!strcmp(path, "/tmp/bb10input-screen-get") && seenScreen)
        || (!strcmp(path, "/tmp/bb10input-bps-get") && seenBps))
        return;
    if (!strcmp(path, "/tmp/bb10input-screen-get")) seenScreen = 1;
    if (!strcmp(path, "/tmp/bb10input-bps-get")) seenBps = 1;
    FILE* f = fopen(path, "w");
    if (f) { fprintf(f, "%s pid=%ld\n", text, (long)getpid()); fclose(f); }
}

static void* keyboard_control_thread(void* unused)
{
    (void)unused;
    if (bps_initialize() != BPS_SUCCESS)
        return NULL;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return NULL;
    struct sockaddr_in address;
    memset(&address, 0, sizeof address);
    address.sin_family = AF_INET;
    address.sin_port = htons(8767);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(fd, (struct sockaddr*)&address, sizeof address) != 0) {
        fprintf(stderr, "bb10input: keyboard control bind failed: %s\n", strerror(errno));
        close(fd);
        return NULL;
    }
    fprintf(stderr, "bb10input: keyboard control on 127.0.0.1:8767\n");
    for (;;) {
        char command[16];
        ssize_t length = recvfrom(fd, command, sizeof command - 1, 0, NULL, NULL);
        if (length <= 0)
            continue;
        command[length] = 0;
        if (command[0] != 'V')
            continue;
        if (command[2] == '1') {
            virtualkeyboard_show();
            fprintf(stderr, "bb10input: virtualkeyboard_show\n");
        } else {
            virtualkeyboard_hide();
            fprintf(stderr, "bb10input: virtualkeyboard_hide\n");
        }
    }
    return NULL;
}

static void start_keyboard_control(void)
{
    pthread_t thread;
    if (pthread_create(&thread, NULL, keyboard_control_thread, NULL) == 0)
        pthread_detach(thread);
}

int bps_get_event(bps_event_t** event, int timeout)
{
    pthread_once(&forwarder_once, forwarder_init);
    marker_once("/tmp/bb10input-bps-get", "bps_get_event");
    if (!real_bps_get_event)
        return BPS_FAILURE;

    int result = real_bps_get_event(event, timeout);
    if (result != BPS_SUCCESS || !event || !*event || input_socket < 0)
        return result;

    if (bps_event_get_domain(*event) != screen_get_domain()
        || bps_event_get_code(*event) != BPS_SCREEN_EVENT)
        return result;

    forward_screen_event(screen_event_get_event(*event));
    return result;
}

int screen_get_event(screen_context_t context, screen_event_t event, uint64_t timeout)
{
    pthread_once(&forwarder_once, forwarder_init);
    marker_once("/tmp/bb10input-screen-get", "screen_get_event");
    if (!real_screen_get_event)
        return -1;
    int result = real_screen_get_event(context, event, timeout);
    if (result == 0)
        forward_screen_event(event);
    return result;
}
