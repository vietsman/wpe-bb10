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
#include <pthread.h>
#include <stdarg.h>
#include <ctype.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include <bps/bps.h>
#include <bps/navigator.h>
#include <bps/screen.h>
#include <bps/virtualkeyboard.h>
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
static int screenSize[2] = { 720, 720 };

static int designUnitForSize(int width, int height)
{
    int min = width < height ? width : height;
    if (width >= 1400)
        return 12;
    if (width >= 1000)
        return 12;
    if (width >= 760)
        return 10;
    if (width >= 700)
        return 8;
    if (min > 0)
        return min / 90 > 4 ? min / 90 : 4;
    return 8;
}

static void queryScreenSize(screen_context_t context)
{
    int count = 0;
    if (screen_get_context_property_iv(context, SCREEN_PROPERTY_DISPLAY_COUNT, &count) != 0 || count <= 0)
        return;
    screen_display_t* displays = calloc((size_t)count, sizeof(screen_display_t));
    if (!displays)
        return;
    if (screen_get_context_property_pv(context, SCREEN_PROPERTY_DISPLAYS, (void**)displays) == 0) {
        int size[2] = { 0, 0 };
        if (screen_get_display_property_iv(displays[0], SCREEN_PROPERTY_SIZE, size) == 0
            && size[0] > 0 && size[1] > 0) {
            screenSize[0] = size[0];
            screenSize[1] = size[1];
        }
    }
    free(displays);
}

/* Signalled after Screen/BPS/touch-session setup is complete so the engine
 * does not spawn WebKit child processes concurrently with this thread opening
 * and closing platform descriptors (QNX spawn returns EBADF on that race). */
volatile int app_setup_complete;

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

static int http_post_call(const char* body, char* out, size_t outSize)
{
    char dummy[256];
    if (!out || outSize == 0) {
        out = dummy;
        outSize = sizeof dummy;
    }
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
    static char request[524288];
    int length = snprintf(request, sizeof request,
        "POST /call HTTP/1.0\r\nHost: 127.0.0.1\r\n"
        "Content-Type: application/x-www-form-urlencoded\r\n"
        "Content-Length: %d\r\n\r\n%s",
        (int)strlen(body), body);
    if (length <= 0 || (size_t)length >= sizeof request
        || send(fd, request, (size_t)length, 0) != length) {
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
    char* bodyStart = strstr(out, "\r\n\r\n");
    if (bodyStart)
        memmove(out, bodyStart + 4, strlen(bodyStart + 4) + 1);
    return 1;
}

static size_t url_encode(char* out, size_t outSize, const char* text)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t used = 0;
    if (!text)
        text = "";
    for (const unsigned char* p = (const unsigned char*)text; *p && used + 4 < outSize; ++p) {
        if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z')
            || (*p >= '0' && *p <= '9') || *p == '-' || *p == '_' || *p == '.' || *p == '~')
            out[used++] = (char)*p;
        else {
            out[used++] = '%';
            out[used++] = hex[*p >> 4];
            out[used++] = hex[*p & 15];
        }
    }
    out[used] = 0;
    return used;
}

static pthread_mutex_t engineCallLock = PTHREAD_MUTEX_INITIALIZER;

static int engine_call(const char* method, const char* id, const char* a1,
    const char* a2, const char* a3, const char* a4, char* out, size_t outSize)
{
    static char body[480000];
    static char encoded[480000];
    pthread_mutex_lock(&engineCallLock);
    size_t used = 0;
    used += (size_t)snprintf(body + used, sizeof body - used,
        "method=%s&token=%s", method, ENGINE_TOKEN);
    if (id && *id)
        used += (size_t)snprintf(body + used, sizeof body - used, "&id=%s", id);
    const char* args[4] = { a1, a2, a3, a4 };
    for (int i = 0; i < 4; ++i) {
        if (!args[i])
            continue;
        url_encode(encoded, sizeof encoded, args[i]);
        used += (size_t)snprintf(body + used, sizeof body - used,
            "&arg%d=%s", i + 1, encoded);
    }
    int result = http_post_call(body, out, outSize);
    pthread_mutex_unlock(&engineCallLock);
    return result;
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

static void sendTouch(int kind, int touch, int x, int y)
{
    char packet[64];
    int length = snprintf(packet, sizeof packet, "T %d %d %d %d", kind, touch, x, y);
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
            sendTouch(kind, 1, x, y);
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

static long long now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000000LL + ts.tv_nsec / 1000;
}

static char chromeViewId[16];
static int chromeSetupState;
static long long chromeNextAttemptUs;

static void findPackageDir(char* out, size_t size)
{
    char exe[1024];
    if (_cmdname(exe) && strchr(exe, '/')) {
        char* slash = strrchr(exe, '/');
        *slash = 0;
        snprintf(out, size, "%s", exe);
        return;
    }
    snprintf(out, size, ".");
}

static int readFileAll(const char* path, char** data, long* size)
{
    FILE* file = fopen(path, "rb");
    if (!file)
        return 0;
    fseek(file, 0, SEEK_END);
    long length = ftell(file);
    fseek(file, 0, SEEK_SET);
    if (length <= 0) {
        fclose(file);
        return 0;
    }
    char* buffer = malloc((size_t)length + 1);
    if (!buffer) {
        fclose(file);
        return 0;
    }
    if (fread(buffer, 1, (size_t)length, file) != (size_t)length) {
        free(buffer);
        fclose(file);
        return 0;
    }
    buffer[length] = 0;
    fclose(file);
    *data = buffer;
    *size = length;
    return 1;
}

/* Create the web-technology chrome view and load the packaged chrome HTML.
 * Runs from the app input loop once the engine HTTP service is listening. */
static void setupChrome(void)
{
    if (chromeSetupState >= 6)
        return;
    if (access("/accounts/1000/shared/misc/bb10-wpe/no-chrome", F_OK) == 0)
        return;
    long long now = now_us();
    if (now < chromeNextAttemptUs)
        return;

    char response[8192];
    char packageDir[512];
    findPackageDir(packageDir, sizeof packageDir);

    while (chromeSetupState < 6) {
        int ok = 0;
        if (chromeSetupState == 0) {
            ok = engine_call("create", NULL, GROUP_NAME, NULL, NULL, NULL,
                response, sizeof response);
            if (ok && isdigit((unsigned char)response[0])) {
                snprintf(chromeViewId, sizeof chromeViewId, "%d", atoi(response));
                logf_("chrome view id=%s", chromeViewId);
                chromeSetupState = 1;
            } else {
                if (ok)
                    logf_("chrome create rejected: %s", response);
                break;
            }
        } else if (chromeSetupState == 1) {
            char sw[16], sh[16];
            snprintf(sw, sizeof sw, "%d", screenSize[0]);
            snprintf(sh, sizeof sh, "%d", screenSize[1]);
            ok = engine_call("setGeometry", chromeViewId, "0", "0", sw, sh,
                response, sizeof response);
            if (!ok) break;
            chromeSetupState = 2;
        } else if (chromeSetupState == 2) {
            ok = engine_call("setZoom", chromeViewId, "1.0", NULL, NULL, NULL,
                response, sizeof response);
            if (!ok) break;
            chromeSetupState = 3;
        } else if (chromeSetupState == 3) {
            ok = engine_call("setZOrder", chromeViewId, "1", NULL, NULL, NULL,
                response, sizeof response);
            if (!ok) break;
            chromeSetupState = 4;
        } else if (chromeSetupState == 4) {
            ok = engine_call("setVisible", chromeViewId, "true", NULL, NULL, NULL,
                response, sizeof response);
            if (!ok) break;
            chromeSetupState = 5;
        } else if (chromeSetupState == 5) {
            char path[700];
            snprintf(path, sizeof path, "%s/chrome/index.html", packageDir);
            char* html = NULL;
            long htmlSize = 0;
            if (!readFileAll(path, &html, &htmlSize)) {
                logf_("chrome html missing: %s", path);
                break;
            }
            char base[256];
            snprintf(base, sizeof base,
                "http://127.0.0.1:8765/?token=" ENGINE_TOKEN
                "&group=" GROUP_NAME "&start=&w=%d&h=%d&du=%d&maxTabs=1&name=Browser10",
                screenSize[0], screenSize[1], designUnitForSize(screenSize[0], screenSize[1]));
            ok = engine_call("loadHtml", chromeViewId, html, base, NULL, NULL,
                response, sizeof response);
            free(html);
            if (!ok) break;
            logf_("chrome loaded (%ld bytes) -> %s", htmlSize, response);
            chromeSetupState = 6;
        }
    }
    if (chromeSetupState < 6)
        chromeNextAttemptUs = now_us() + 200000;
    else
        logf_("chrome setup complete");
}

static void logWindows(screen_context_t context, const char* tag)
{
    int count = 0;
    if (screen_get_context_property_iv(context, SCREEN_PROPERTY_WINDOW_COUNT, &count) != 0) {
        logf_("%s windows: count failed: %s", tag, strerror(errno));
        return;
    }
    logf_("%s windows: count=%d", tag, count);
    if (count <= 0)
        return;
    screen_window_t* wins = calloc((size_t)count, sizeof(screen_window_t));
    if (!wins)
        return;
    if (screen_get_context_property_pv(context, SCREEN_PROPERTY_WINDOWS, (void**)wins) == 0) {
        for (int i = 0; i < count; ++i) {
            int pos[2] = { 0, 0 }, sz[2] = { 0, 0 }, vis = -1, z = 0, sens = -1, owner = -1;
            char grp[128] = "", id[128] = "", cls[128] = "";
            screen_get_window_property_iv(wins[i], SCREEN_PROPERTY_POSITION, pos);
            screen_get_window_property_iv(wins[i], SCREEN_PROPERTY_SIZE, sz);
            screen_get_window_property_iv(wins[i], SCREEN_PROPERTY_VISIBLE, &vis);
            screen_get_window_property_iv(wins[i], SCREEN_PROPERTY_ZORDER, &z);
            screen_get_window_property_iv(wins[i], SCREEN_PROPERTY_SENSITIVITY, &sens);
            screen_get_window_property_iv(wins[i], SCREEN_PROPERTY_OWNER_PID, &owner);
            screen_get_window_property_cv(wins[i], SCREEN_PROPERTY_GROUP, sizeof grp - 1, grp);
            screen_get_window_property_cv(wins[i], SCREEN_PROPERTY_ID_STRING, sizeof id - 1, id);
            screen_get_window_property_cv(wins[i], SCREEN_PROPERTY_CLASS, sizeof cls - 1, cls);
            logf_("%s win[%d] pos=%d,%d size=%dx%d vis=%d z=%d sens=%d owner=%d grp='%s' id='%s' cls='%s'",
                tag, i, pos[0], pos[1], sz[0], sz[1], vis, z, sens, owner, grp, id, cls);
        }
    }
    free(wins);
}

static void sendKeyPacket(int down, int scan, int sym, int cap, int mods)
{
    if (udpSocket < 0)
        return;
    char packet[64];
    int length = snprintf(packet, sizeof packet, "K %d %d %d %d",
        down, scan, sym ? sym : cap, mods);
    if (length > 0)
        sendto(udpSocket, packet, (size_t)length, 0,
            (struct sockaddr*)&inputAddress, sizeof inputAddress);
}

/* Virtual keyboard control: the engine asks the app process to show/hide the
 * system VKB over UDP 127.0.0.1:8767 ("V <mode> <viewId>", mode 0 hide,
 * 1 show, 2 show symbol picker).  The VKB belongs to the app process that owns
 * the Screen context.  When the request comes from the chrome view, the VKB
 * events resize the chrome view so the address bar stays above the keyboard. */
static volatile int vkbChromeRequested = 0;

static void* keyboard_control_thread(void* unused)
{
    (void)unused;
    bps_initialize();
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return NULL;
    struct sockaddr_in address;
    memset(&address, 0, sizeof address);
    address.sin_family = AF_INET;
    address.sin_port = htons(8767);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(fd, (struct sockaddr*)&address, sizeof address) != 0) {
        logf_("vkb: bind failed: %s", strerror(errno));
        close(fd);
        return NULL;
    }
    logf_("vkb: control on 127.0.0.1:8767");
    for (;;) {
        char command[32];
        ssize_t length = recvfrom(fd, command, sizeof command - 1, 0, NULL, NULL);
        if (length <= 0)
            continue;
        command[length] = 0;
        if (command[0] != 'V')
            continue;
        int mode = 0;
        unsigned requestedView = 0;
        if (sscanf(command, "V %d %u", &mode, &requestedView) < 1)
            continue;
        char id[16];
        snprintf(id, sizeof id, "%u", requestedView);
        vkbChromeRequested = chromeViewId[0] && strcmp(id, chromeViewId) == 0;
        if (mode == 0) {
            virtualkeyboard_hide();
            logf_("vkb: hide view=%u", requestedView);
        } else if (mode == 2) {
            /* The chrome is HTML rendered by WPE, not a native BB10 WebView,
             * so the system Sym picker never opens for it.  Draw the picker
             * in the chrome instead; on physical-keyboard devices (Classic,
             * Q10) the system VKB cannot be shown at all. */
            if (chromeViewId[0]) {
                char script[96];
                snprintf(script, sizeof script, "window.chromeSym&&window.chromeSym(%s,%u)",
                    vkbChromeRequested ? "true" : "false", requestedView);
                engine_call("executeJavaScript", chromeViewId, script, NULL, NULL, NULL, NULL, 0);
            }
            logf_("vkb: sym view=%u chrome=%d", requestedView, vkbChromeRequested);
        } else {
            virtualkeyboard_change_options(VIRTUALKEYBOARD_LAYOUT_DEFAULT, VIRTUALKEYBOARD_ENTER_DEFAULT);
            virtualkeyboard_show();
            logf_("vkb: show mode=%d view=%u", mode, requestedView);
        }
    }
    return NULL;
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
    queryScreenSize(context);
    logf_("screen size %dx%d du=%d", screenSize[0], screenSize[1],
        designUnitForSize(screenSize[0], screenSize[1]));
    int size[2] = { screenSize[0], screenSize[1] };
    int format = SCREEN_FORMAT_RGBA8888;
    int usage = SCREEN_USAGE_WRITE;
    int zorder = 1000;
    screen_set_window_property_iv(window, SCREEN_PROPERTY_SIZE, size);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_FORMAT, &format);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_USAGE, &usage);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_ZORDER, &zorder);
    int idleMode = SCREEN_IDLE_MODE_KEEP_AWAKE;
    screen_set_window_property_iv(window, SCREEN_PROPERTY_IDLE_MODE, &idleMode);
    screen_create_window_buffers(window, 1);
    fillWindow(40, 40, 40);
    int visible = 1;
    screen_set_window_property_iv(window, SCREEN_PROPERTY_VISIBLE, &visible);

    if (bps_initialize() != BPS_SUCCESS)
        return 1;
    navigator_request_events(0);
    int navigatorDomain = navigator_get_domain();
    virtualkeyboard_request_events(0);
    int vkbDomain = virtualkeyboard_get_domain();
    {
        pthread_t vkbThread;
        if (pthread_create(&vkbThread, NULL, keyboard_control_thread, NULL) == 0)
            pthread_detach(vkbThread);
    }
    if (screen_create_session_type(&touchSession, context, SCREEN_EVENT_MTOUCH_TOUCH) == 0) {
        int sessionZOrder = 1;
        screen_set_session_property_iv(touchSession, SCREEN_PROPERTY_ZORDER, &sessionZOrder);
        screen_flush_context(context, 0);
        logf_("touch session created");
    }
    if (screen_request_events(context) != BPS_SUCCESS)
        return 1;
    int screenDomain = screen_get_domain();
    logWindows(context, "app");

    udpSocket = socket(AF_INET, SOCK_DGRAM, 0);
    memset(&inputAddress, 0, sizeof inputAddress);
    inputAddress.sin_family = AF_INET;
    inputAddress.sin_port = htons(INPUT_PORT);
    inputAddress.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    app_setup_complete = 1;

    /* Execute the script file only when explicitly enabled for manual tests.
     * Polling an eMMC file on the input loop causes periodic scroll hitches. */
    FILE* script = NULL;
    long scriptOffset = 0;
    long long nextScriptCheck = 0;
    int scriptPolling = getenv("BB10_ENABLE_TEST_SCRIPT") != NULL;

    long long lastWindowLogUs = 0;
    for (;;) {
        setupChrome();
        if (now_us() - lastWindowLogUs > 5000000) {
            lastWindowLogUs = now_us();
            logWindows(context, "app");
        }

        /* New script lines? Poll cheaply instead of opening the file on every
         * input batch (script commands are manual tests only). */
        if (scriptPolling) {
            long long now = now_us();
            if (now >= nextScriptCheck) {
                nextScriptCheck = now + 2000000;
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
            }
        }

        /* Screen events (touches are forwarded to the engine). Drain all
         * queued events so fast finger movement is not throttled. */
        bps_event_t* event = NULL;
        int rc = bps_get_event(&event, 100);
        while (rc == BPS_SUCCESS && event) {
            if (bps_event_get_domain(event) == screenDomain
                && bps_event_get_code(event) == BPS_SCREEN_EVENT) {
                screen_event_t screenEvent = screen_event_get_event(event);
                int type = 0;
                screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_TYPE, &type);
                if (type == SCREEN_EVENT_MTOUCH_TOUCH || type == SCREEN_EVENT_MTOUCH_MOVE || type == SCREEN_EVENT_MTOUCH_RELEASE) {
                    int position[2] = { 0, 0 };
                    int touchId = 0;
                    screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_POSITION, position);
                    if (screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_TOUCH_ID, &touchId) != 0)
                        screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_SEQUENCE_ID, &touchId);
                    int kind = type == SCREEN_EVENT_MTOUCH_TOUCH ? 0 : (type == SCREEN_EVENT_MTOUCH_MOVE ? 1 : 2);
                    if (kind != 1)
                        logf_("touch %d %d,%d", kind, position[0], position[1]);
                    sendTouch(kind, touchId, position[0], position[1]);
                } else if (type == SCREEN_EVENT_KEYBOARD) {
                    int flags = 0, sym = 0, cap = 0, scan = 0, mods = 0;
                    screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_KEY_FLAGS, &flags);
                    screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_KEY_SYM, &sym);
                    screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_KEY_CAP, &cap);
                    screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_KEY_SCAN, &scan);
                    screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_KEY_MODIFIERS, &mods);
                    sendKeyPacket((flags & SCREEN_FLAG_KEY_DOWN) != 0 ? 1 : 0,
                        scan, sym, cap, mods);
                }
            } else if (bps_event_get_domain(event) == vkbDomain) {
                int code = bps_event_get_code(event);
                if (code == VIRTUALKEYBOARD_EVENT_VISIBLE) {
                    int height = 0;
                    if (virtualkeyboard_get_height(&height) != BPS_SUCCESS || height <= 0)
                        height = 300;
                    logf_("vkb: visible height=%d chrome=%d", height, vkbChromeRequested);
                    if (vkbChromeRequested && chromeViewId[0]) {
                        int chromeHeight = screenSize[1] - height;
                        if (chromeHeight < 200)
                            chromeHeight = 200;
                        char w[16], h[16];
                        snprintf(w, sizeof w, "%d", screenSize[0]);
                        snprintf(h, sizeof h, "%d", chromeHeight);
                        engine_call("setGeometry", chromeViewId, "0", "0", w, h,
                            NULL, NULL);
                    }
                } else if (code == VIRTUALKEYBOARD_EVENT_HIDDEN) {
                    logf_("vkb: hidden chrome=%d", vkbChromeRequested);
                    if (vkbChromeRequested && chromeViewId[0]) {
                        char w[16], h[16];
                        snprintf(w, sizeof w, "%d", screenSize[0]);
                        snprintf(h, sizeof h, "%d", screenSize[1]);
                        engine_call("setGeometry", chromeViewId, "0", "0", w, h,
                            NULL, NULL);
                    }
                    vkbChromeRequested = 0;
                }
            } else if (bps_event_get_domain(event) == navigatorDomain
                && bps_event_get_code(event) == NAVIGATOR_SYSKEY_PRESS) {
                int key = navigator_event_get_syskey_key(event);
                const char* id = navigator_event_get_syskey_id(event);
                if (key == NAVIGATOR_SYSKEY_BACK) {
                    navigator_syskey_press_response(id, true);
                    char response[256];
                    engine_call("back", NULL, NULL, NULL, NULL, NULL,
                        response, sizeof response);
                    logf_("back key -> %s", response);
                } else {
                    navigator_syskey_press_response(id, false);
                }
            } else if (bps_event_get_domain(event) == navigatorDomain
                && bps_event_get_code(event) == NAVIGATOR_EXIT) {
                /* The user closed the app.  Exit now: the navigator gives us
                 * 3 seconds, and a lingering process keeps the home screen
                 * icon greyed out and unlaunchable.  The WPE children exit
                 * when our IPC connection closes. */
                logf_("navigator exit");
                _exit(0);
            }
            rc = bps_get_event(&event, 0);
        }
    }
    return 0;
}
