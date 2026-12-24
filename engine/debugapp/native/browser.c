/*
 * Browser10 debug test app.
 *
 * Owns the BB10 platform (application window, window group, touch session) and
 * executes commands appended to a script file on the device, so experiments do
 * not need a rebuild:
 *
 *   /accounts/1000/shared/misc/bb10-wpe/debug-script.txt
 *
 * Commands (one per line, executed in order, results in debug-log.txt):
 *   mark <text>
 *   win visible 0|1
 *   win z <n>
 *   win sens never|test|always
 *   win color <RRGGBB>
 *   view create
 *   view load <url>
 *   view html <file>
 *   view js <script>
 *   view geom <x> <y> <w> <h>
 *   view visible 0|1
 *   view destroy
 *   touch down|move|up <x> <y>
 *   http <query>
 *   sleep <ms>
 */
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include <bps/bps.h>
#include <bps/screen.h>
#include <screen/screen.h>

#define GROUP_NAME "bbdebugapp"
#define ENGINE_PORT 8765
#define ENGINE_TOKEN "gate0token"
#define INPUT_PORT 8766
#define DEFAULT_SCRIPT_PATH "/accounts/1000/shared/misc/bb10-wpe/debug-script.txt"
#define DEFAULT_LOG_PATH "/accounts/1000/shared/misc/bb10-wpe/debug-log.txt"

static const char* scriptPath = DEFAULT_SCRIPT_PATH;
static const char* logPath = DEFAULT_LOG_PATH;

static FILE* logFile;
static screen_window_t window;
static int udpSocket = -1;
static struct sockaddr_in inputAddress;
static int viewId = -1;

static void logf_(const char* format, ...)
{
    if (!logFile)
        logFile = fopen(logPath, "a");
    if (!logFile)
        return;
    time_t now = time(NULL);
    fprintf(logFile, "[%ld] ", (long)now);
    va_list args;
    va_start(args, format);
    vfprintf(logFile, format, args);
    va_end(args);
    fputc('\n', logFile);
    fflush(logFile);
}

static int http_call(const char* query, char* out, size_t outSize)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return 0;
    struct sockaddr_in address;
    memset(&address, 0, sizeof address);
    address.sin_family = AF_INET;
    address.sin_port = htons(ENGINE_PORT);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(fd, (struct sockaddr*)&address, sizeof address) != 0) {
        close(fd);
        return 0;
    }
    char request[16384];
    int length = snprintf(request, sizeof request,
        "GET /call?%s&token=" ENGINE_TOKEN " HTTP/1.0\r\nHost: 127.0.0.1\r\n\r\n", query);
    if (send(fd, request, (size_t)length, 0) != length) {
        close(fd);
        return 0;
    }
    size_t used = 0;
    for (;;) {
        ssize_t count = recv(fd, out + used, outSize - 1 - used, 0);
        if (count <= 0)
            break;
        used += (size_t)count;
        if (used + 1 >= outSize)
            break;
    }
    out[used] = 0;
    close(fd);
    char* body = strstr(out, "\r\n\r\n");
    if (body)
        memmove(out, body + 4, strlen(body + 4) + 1);
    return 1;
}

static void fillWindow(int red, int green, int blue)
{
    screen_buffer_t buffer = NULL;
    screen_get_window_property_pv(window, SCREEN_PROPERTY_RENDER_BUFFERS, (void**)&buffer);
    if (!buffer)
        return;
    void* pixels = NULL;
    int stride = 0;
    int size[2] = { 0, 0 };
    screen_get_window_property_iv(window, SCREEN_PROPERTY_SIZE, size);
    screen_get_buffer_property_pv(buffer, SCREEN_PROPERTY_POINTER, &pixels);
    screen_get_buffer_property_iv(buffer, SCREEN_PROPERTY_STRIDE, &stride);
    if (!pixels)
        return;
    for (int y = 0; y < size[1]; ++y) {
        unsigned char* row = (unsigned char*)pixels + (size_t)y * stride;
        for (int x = 0; x < size[0]; ++x) {
            row[x * 4 + 0] = (unsigned char)(red & 0xff);
            row[x * 4 + 1] = (unsigned char)(green & 0xff);
            row[x * 4 + 2] = (unsigned char)(blue & 0xff);
            row[x * 4 + 3] = 0xff;
        }
    }
    int dirty[4] = { 0, 0, size[0], size[1] };
    screen_post_window(window, buffer, 1, dirty, 0);
}

static void sendTouch(int kind, int x, int y)
{
    char packet[64];
    int length = snprintf(packet, sizeof packet, "T %d %d %d %d", kind, 1, x, y);
    if (udpSocket >= 0 && length > 0)
        sendto(udpSocket, packet, (size_t)length, 0, (struct sockaddr*)&inputAddress, sizeof inputAddress);
}

static void execute(const char* line, screen_context_t context)
{
    char command[1024];
    snprintf(command, sizeof command, "%s", line);
    char* save = NULL;
    char* verb = strtok_r(command, " ", &save);
    if (!verb || verb[0] == '#')
        return;
    char* what = strtok_r(NULL, " ", &save);
    char* rest = save;

    char response[8192];
    if (!strcmp(verb, "mark")) {
        logf_("mark %s", rest ? rest : "");
    } else if (!strcmp(verb, "win") && what) {
        if (!strcmp(what, "visible") && rest) {
            int value = atoi(rest);
            screen_set_window_property_iv(window, SCREEN_PROPERTY_VISIBLE, &value);
            logf_("win visible=%d", value);
        } else if (!strcmp(what, "z") && rest) {
            int value = atoi(rest);
            screen_set_window_property_iv(window, SCREEN_PROPERTY_ZORDER, &value);
            logf_("win z=%d", value);
        } else if (!strcmp(what, "sens") && rest) {
            int value = !strcmp(rest, "never") ? SCREEN_SENSITIVITY_NEVER
                : (!strcmp(rest, "always") ? SCREEN_SENSITIVITY_ALWAYS : SCREEN_SENSITIVITY_TEST);
            screen_set_window_property_iv(window, SCREEN_PROPERTY_SENSITIVITY, &value);
            logf_("win sens=%d", value);
        } else if (!strcmp(what, "color") && rest) {
            unsigned color = (unsigned)strtoul(rest, NULL, 16);
            fillWindow((color >> 16) & 0xff, (color >> 8) & 0xff, color & 0xff);
            logf_("win color=%06x", color);
        }
    } else if (!strcmp(verb, "view")) {
        if (!what || !strcmp(what, "create")) {
            char query[256];
            snprintf(query, sizeof query, "method=create&group=" GROUP_NAME);
            if (http_call(query, response, sizeof response)) {
                viewId = atoi(response);
                logf_("view create id=%d", viewId);
            } else
                logf_("view create failed");
        } else if (!strcmp(what, "load") && rest && viewId >= 0) {
            char* query = malloc(strlen(rest) + 64);
            snprintf(query, strlen(rest) + 64, "method=loadURL&id=%d&arg1=%s", viewId, rest);
            int ok = http_call(query, response, sizeof response);
            free(query);
            logf_("view load ok=%d url=%s", ok, rest);
        } else if (!strcmp(what, "html") && rest && viewId >= 0) {
            char* html = NULL;
            long size = 0;
            FILE* file = fopen(rest, "r");
            if (file) {
                fseek(file, 0, SEEK_END);
                size = ftell(file);
                fseek(file, 0, SEEK_SET);
                html = malloc((size_t)size + 1);
                if (html)
                    fread(html, 1, (size_t)size, file);
                fclose(file);
            }
            if (html) {
                html[size] = 0;
                char* encoded = malloc((size_t)size * 3 + 1);
                size_t out = 0;
                for (long i = 0; i < size; ++i) {
                    unsigned char c = (unsigned char)html[i];
                    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
                        || c == '-' || c == '_' || c == '.' || c == '~')
                        encoded[out++] = (char)c;
                    else
                        out += (size_t)sprintf(encoded + out, "%%%02X", c);
                }
                encoded[out] = 0;
                char* query = malloc(out + 64);
                snprintf(query, out + 64, "method=loadHtml&id=%d&arg1=%s", viewId, encoded);
                int ok = http_call(query, response, sizeof response);
                free(query);
                free(encoded);
                free(html);
                logf_("view html ok=%d file=%s", ok, rest);
            }
        } else if (!strcmp(what, "js") && rest && viewId >= 0) {
            char* query = malloc(strlen(rest) + 64);
            snprintf(query, strlen(rest) + 64, "method=executeJavaScript&id=%d&arg1=%s", viewId, rest);
            int ok = http_call(query, response, sizeof response);
            free(query);
            logf_("view js ok=%d resultId=%s", ok, response);
        } else if (!strcmp(what, "geom") && rest && viewId >= 0) {
            int x = 0, y = 0, w = 0, h = 0;
            if (sscanf(rest, "%d %d %d %d", &x, &y, &w, &h) == 4) {
                char query[128];
                snprintf(query, sizeof query, "method=setGeometry&id=%d&arg1=%d&arg2=%d&arg3=%d&arg4=%d",
                    viewId, x, y, w, h);
                http_call(query, response, sizeof response);
                logf_("view geom %d,%d %dx%d", x, y, w, h);
            }
        } else if (!strcmp(what, "visible") && rest && viewId >= 0) {
            char query[128];
            snprintf(query, sizeof query, "method=setVisible&id=%d&arg1=%d", viewId, atoi(rest));
            http_call(query, response, sizeof response);
            logf_("view visible=%d", atoi(rest));
        } else if (!strcmp(what, "destroy") && viewId >= 0) {
            char query[128];
            snprintf(query, sizeof query, "method=destroy&id=%d", viewId);
            http_call(query, response, sizeof response);
            logf_("view destroy id=%d", viewId);
            viewId = -1;
        }
    } else if (!strcmp(verb, "touch") && what && rest) {
        int kind = !strcmp(what, "down") ? 0 : (!strcmp(what, "move") ? 1 : 2);
        int x = 0, y = 0;
        if (sscanf(rest, "%d %d", &x, &y) == 2) {
            sendTouch(kind, x, y);
            logf_("touch %d %d,%d", kind, x, y);
        }
    } else if (!strcmp(verb, "http")) {
        if (rest && http_call(rest, response, sizeof response))
            logf_("http %s -> %s", rest, response);
        else
            logf_("http %s failed", rest ? rest : "");
    } else if (!strcmp(verb, "sleep")) {
        int ms = rest && *rest ? atoi(rest) : (what ? atoi(what) : 100);
        logf_("sleep %d", ms);
        usleep((useconds_t)ms * 1000);
    } else
        logf_("unknown command: %s", line);
    (void)context;
}

int main(void)
{
    screen_context_t context = NULL;
    screen_session_t touchSession = NULL;
    if (getenv("BB10_TEST_SCRIPT"))
        scriptPath = getenv("BB10_TEST_SCRIPT");
    if (getenv("BB10_TEST_LOG"))
        logPath = getenv("BB10_TEST_LOG");

    logf_("== debug app start");
    if (screen_create_context(&context, SCREEN_APPLICATION_CONTEXT) != 0)
        return 1;
    if (screen_create_window_type(&window, context, SCREEN_APPLICATION_WINDOW) != 0)
        return 1;
    if (screen_create_window_group(window, GROUP_NAME) != 0)
        logf_("group exists: %s", strerror(errno));
    int size[2] = { 720, 720 };
    int format = SCREEN_FORMAT_RGBA8888;
    int usage = SCREEN_USAGE_WRITE;
    int zorder = 0;
    screen_set_window_property_iv(window, SCREEN_PROPERTY_SIZE, size);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_FORMAT, &format);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_USAGE, &usage);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_ZORDER, &zorder);
    screen_create_window_buffers(window, 1);
    fillWindow(0, 0, 0);
    int visible = 1;
    screen_set_window_property_iv(window, SCREEN_PROPERTY_VISIBLE, &visible);

    if (bps_initialize() != BPS_SUCCESS)
        return 1;
    if (screen_create_session_type(&touchSession, context, SCREEN_EVENT_MTOUCH_TOUCH) == 0) {
        int sessionZOrder = 1;
        screen_set_session_property_iv(touchSession, SCREEN_PROPERTY_ZORDER, &sessionZOrder);
        screen_flush_context(context, 0);
        logf_("touch session created");
    }
    if (screen_request_events(context) != BPS_SUCCESS)
        return 1;
    int screenDomain = screen_get_domain();

    udpSocket = socket(AF_INET, SOCK_DGRAM, 0);
    memset(&inputAddress, 0, sizeof inputAddress);
    inputAddress.sin_family = AF_INET;
    inputAddress.sin_port = htons(INPUT_PORT);
    inputAddress.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    /* Execute the whole script file at startup so a prepared script runs as
     * soon as the app opens (manual testing); truncate it between runs. */
    FILE* script = NULL;
    long scriptOffset = 0;

    for (;;) {
        /* New script lines? */
        script = fopen(scriptPath, "r");
        if (script) {
            fseek(script, scriptOffset, SEEK_SET);
            char line[1024];
            while (fgets(line, sizeof line, script)) {
                size_t length = strlen(line);
                if (length && line[length - 1] == '\n')
                    line[length - 1] = 0;
                scriptOffset += (long)length;
                execute(line, context);
            }
            fclose(script);
        }

        /* Screen events (touches are forwarded to the engine). */
        bps_event_t* event = NULL;
        if (bps_get_event(&event, 100) == BPS_SUCCESS && event
            && bps_event_get_domain(event) == screenDomain
            && bps_event_get_code(event) == BPS_SCREEN_EVENT) {
            screen_event_t screenEvent = screen_event_get_event(event);
            int type = 0;
            screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_TYPE, &type);
            if (type == SCREEN_EVENT_MTOUCH_TOUCH || type == SCREEN_EVENT_MTOUCH_MOVE || type == SCREEN_EVENT_MTOUCH_RELEASE) {
                int position[2] = { 0, 0 };
                screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_POSITION, position);
                int kind = type == SCREEN_EVENT_MTOUCH_TOUCH ? 0 : (type == SCREEN_EVENT_MTOUCH_MOVE ? 1 : 2);
                sendTouch(kind, position[0], position[1]);
                logf_("screen touch %d %d,%d", kind, position[0], position[1]);
            } else
                logf_("screen event type=%d", type);
        }
    }
    return 0;
}
