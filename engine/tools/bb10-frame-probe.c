/* Poll the engine API's viewInfo renderCount at a fixed interval and log
 * monotonic timestamps so frame intervals can be analysed off-device.
 * Usage: bb10-frame-probe <viewId> <seconds> <outfile> [interval_ms] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <time.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000LL;
}

static int connect_engine(void)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons(8765);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(fd, (struct sockaddr*)&addr, sizeof addr) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

int main(int argc, char** argv)
{
    if (argc < 4) {
        fprintf(stderr, "usage: %s <viewId> <seconds> <outfile> [interval_ms]\n", argv[0]);
        return 2;
    }
    int viewId = atoi(argv[1]);
    int seconds = atoi(argv[2]);
    const char* outPath = argv[3];
    int interval = argc > 4 ? atoi(argv[4]) : 20;
    if (interval < 5)
        interval = 5;

    FILE* out = fopen(outPath, "w");
    if (!out) {
        fprintf(stderr, "open %s: %s\n", outPath, strerror(errno));
        return 1;
    }
    int fd = connect_engine();
    if (fd < 0) {
        fprintf(stderr, "connect failed: %s\n", strerror(errno));
        return 1;
    }
    char request[256];
    int reqLen = snprintf(request, sizeof request,
        "GET /call?token=gate0token&method=viewInfo&id=%d HTTP/1.1\r\n"
        "Host: 127.0.0.1\r\nConnection: keep-alive\r\n\r\n", viewId);
    char buffer[8192];
    long long end = now_ms() + (long long)seconds * 1000LL;
    while (now_ms() < end) {
        long long t = now_ms();
        if (send(fd, request, (size_t)reqLen, 0) != reqLen) {
            close(fd);
            fd = connect_engine();
            if (fd < 0)
                break;
            continue;
        }
        /* Read headers + body. */
        size_t used = 0;
        long contentLength = -1;
        size_t headerEnd = 0;
        int ok = 0;
        while (used < sizeof buffer - 1) {
            ssize_t n = recv(fd, buffer + used, sizeof buffer - 1 - used, 0);
            if (n <= 0) {
                ok = 0;
                break;
            }
            used += (size_t)n;
            buffer[used] = 0;
            if (!headerEnd) {
                char* sep = strstr(buffer, "\r\n\r\n");
                if (sep) {
                    headerEnd = (size_t)(sep - buffer) + 4;
                    char* cl = strstr(buffer, "Content-Length:");
                    if (cl)
                        contentLength = strtol(cl + 15, NULL, 10);
                }
            }
            if (headerEnd && contentLength >= 0 && used >= headerEnd + (size_t)contentLength) {
                ok = 1;
                break;
            }
        }
        if (!ok) {
            close(fd);
            fd = connect_engine();
            if (fd < 0)
                break;
            continue;
        }
        char* rc = strstr(buffer + headerEnd, "\"renderCount\":");
        if (rc) {
            unsigned long long count = strtoull(rc + 14, NULL, 10);
            fprintf(out, "%lld %llu\n", t, count);
        }
        long long next = t + interval;
        long long wait = next - now_ms();
        if (wait > 0)
            usleep((useconds_t)(wait * 1000));
    }
    fclose(out);
    close(fd);
    return 0;
}
