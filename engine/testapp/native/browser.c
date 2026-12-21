/*
 * Browser10 engine test app.
 *
 * Owns the BB10 platform (application window, window group, touch session),
 * drives the Browser10 engine over HTTP on 127.0.0.1:8765, loads a
 * self-testing page, forwards touches to the engine's UDP input port, and
 * writes a report with the page's counters (touch events, scroll position,
 * typed text) once per second.
 *
 * Report: /accounts/1000/shared/misc/bb10-wpe/test-report.txt
 */
#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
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

#define GROUP_NAME "bbtestapp"
#define ENGINE_PORT 8765
#define ENGINE_TOKEN "gate0token"
#define INPUT_PORT 8766
#define REPORT_PATH "/accounts/1000/shared/misc/bb10-wpe/test-report.txt"
#define PAGE_PATH "/accounts/1000/shared/misc/bb10-wpe/test-page.html"

static FILE* report;
static void reportf(const char* format, ...)
{
    if (!report)
        report = fopen(REPORT_PATH, "w");
    if (!report)
        return;
    va_list args;
    va_start(args, format);
    vfprintf(report, format, args);
    va_end(args);
    fflush(report);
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
    char request[8192];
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

static int http_post(const char* body, char* out, size_t outSize)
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
    char header[256];
    int headerLength = snprintf(header, sizeof header,
        "POST /call HTTP/1.0\r\nHost: 127.0.0.1\r\n"
        "Content-Type: application/x-www-form-urlencoded\r\nContent-Length: %d\r\n\r\n",
        (int)strlen(body));
    if (send(fd, header, (size_t)headerLength, 0) != headerLength
        || send(fd, body, strlen(body), 0) != (ssize_t)strlen(body)) {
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
    char* replyBody = strstr(out, "\r\n\r\n");
    if (replyBody)
        memmove(out, replyBody + 4, strlen(replyBody + 4) + 1);
    return 1;
}

static const char* testPage()
{
    return "<!doctype html><html><head><meta name=viewport content=\"width=device-width\">"
        "<style>body{margin:0;font:28px sans-serif}#box{height:4000px;"
        "background:linear-gradient(#fff,#000);color:#000}input{font-size:36px;width:90%}"
        "</style></head><body><div id=box><h1>Browser10 test</h1>"
        "<input id=inp placeholder=\"tap to type\">"
        "<div id=out>waiting</div></div>"
        "<script>var T=0,M=0,E=0;function up(){var v=document.getElementById('inp').value;"
        "document.getElementById('out').textContent='touch '+T+' move '+M+' end '+E"
        "+' scroll '+Math.round(scrollY)+' input '+v.length;"
        "document.title='T'+T+' M'+M+' E'+E+' S'+Math.round(scrollY)+' I'+v.length;}"
        "addEventListener('touchstart',function(){T++;up()},true);"
        "addEventListener('touchmove',function(){M++;up()},true);"
        "addEventListener('touchend',function(){E++;up()},true);"
        "document.getElementById('inp').addEventListener('input',up,true);up();</script>"
        "</body></html>";
}

int main(void)
{
    screen_context_t context = NULL;
    screen_window_t window = NULL;
    screen_session_t touchSession = NULL;

    reportf("== Browser10 test app start\n");

    if (screen_create_context(&context, SCREEN_APPLICATION_CONTEXT) != 0) {
        reportf("context failed: %s\n", strerror(errno));
        return 1;
    }
    if (screen_create_window_type(&window, context, SCREEN_APPLICATION_WINDOW) != 0) {
        reportf("window failed: %s\n", strerror(errno));
        return 1;
    }
    if (screen_create_window_group(window, GROUP_NAME) != 0) {
        reportf("group failed: %s\n", strerror(errno));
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
    int dirty[4] = { 0, 0, 720, 720 };
    screen_post_window(window, buffer, 1, dirty, 0);
    int visible = 1;
    screen_set_window_property_iv(window, SCREEN_PROPERTY_VISIBLE, &visible);

    if (bps_initialize() != BPS_SUCCESS) {
        reportf("bps failed\n");
        return 1;
    }
    if (screen_create_session_type(&touchSession, context, SCREEN_EVENT_MTOUCH_TOUCH) == 0) {
        int sessionZOrder = 1;
        screen_set_session_property_iv(touchSession, SCREEN_PROPERTY_ZORDER, &sessionZOrder);
        screen_flush_context(context, 0);
        reportf("touch session created\n");
    } else
        reportf("touch session failed: %s\n", strerror(errno));
    if (screen_request_events(context) != BPS_SUCCESS) {
        reportf("screen_request_events failed: %s\n", strerror(errno));
        return 1;
    }
    int screenDomain = screen_get_domain();

    /* The engine forwards touches from this app to the page. */
    int udp = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in inputAddress;
    memset(&inputAddress, 0, sizeof inputAddress);
    inputAddress.sin_family = AF_INET;
    inputAddress.sin_port = htons(INPUT_PORT);
    inputAddress.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    char response[8192];
    if (!http_call("method=create&group=" GROUP_NAME, response, sizeof response)) {
        reportf("engine create failed (is bb10-engine running?)\n");
        return 1;
    }
    int viewId = atoi(response);
    reportf("view id=%d\n", viewId);

    /* Percent-encode the page into a data: URL (file:// is not loadable). */
    static char encoded[8192];
    {
        const char* page = testPage();
        size_t out = 0;
        for (const unsigned char* c = (const unsigned char*)page; *c && out + 4 < sizeof encoded; ++c) {
            if ((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9')
                || *c == '-' || *c == '_' || *c == '.' || *c == '~')
                encoded[out++] = (char)*c;
            else
                out += (size_t)snprintf(encoded + out, sizeof encoded - out, "%%%02X", *c);
        }
        encoded[out] = 0;
    }
    char* body = malloc(strlen(encoded) + 128);
    snprintf(body, strlen(encoded) + 128,
        "method=loadHtml&id=%d&token=" ENGINE_TOKEN "&arg1=%s", viewId, encoded);
    http_post(body, response, sizeof response);
    free(body);

    time_t deadline = time(NULL) + 300;
    time_t nextPoll = 0;
    while (time(NULL) < deadline) {
        bps_event_t* event = NULL;
        if (bps_get_event(&event, 200) == BPS_SUCCESS && event) {
            if (bps_event_get_domain(event) == screenDomain && bps_event_get_code(event) == BPS_SCREEN_EVENT) {
                screen_event_t screenEvent = screen_event_get_event(event);
                int type = 0;
                screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_TYPE, &type);
                if (type == SCREEN_EVENT_MTOUCH_TOUCH || type == SCREEN_EVENT_MTOUCH_MOVE || type == SCREEN_EVENT_MTOUCH_RELEASE) {
                    int position[2] = { 0, 0 };
                    int sequence = 0;
                    screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_POSITION, position);
                    screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_SEQUENCE_ID, &sequence);
                    int kind = type == SCREEN_EVENT_MTOUCH_TOUCH ? 0 : (type == SCREEN_EVENT_MTOUCH_MOVE ? 1 : 2);
                    char packet[96];
                    int length = snprintf(packet, sizeof packet, "T %d %d %d %d", kind, sequence, position[0], position[1]);
                    if (udp >= 0 && length > 0)
                        sendto(udp, packet, (size_t)length, 0, (struct sockaddr*)&inputAddress, sizeof inputAddress);
                    reportf("touch %d %d,%d\n", kind, position[0], position[1]);
                }
            }
        }
        if (time(NULL) >= nextPoll) {
            nextPoll = time(NULL) + 1;
            char pollQuery[128];
            snprintf(pollQuery, sizeof pollQuery, "method=getState&id=%d", viewId);
            if (http_call(pollQuery, response, sizeof response)) {
                char* title = strstr(response, "\"title\":\"");
                if (title) {
                    title += 9;
                    char* end = strchr(title, '"');
                    if (end) {
                        *end = 0;
                        reportf("state %s\n", title);
                    }
                }
            }
        }
    }
    reportf("== test app done\n");
    screen_stop_events(context);
    bps_shutdown();
    return 0;
}
