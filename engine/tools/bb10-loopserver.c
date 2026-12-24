/* Minimal loopback HTTP server for page-load tests.
 * Usage: bb10-loopserver <root-dir> <port> <logfile>
 */
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

static long fileSize(const char* path) {
    struct stat st;
    return (stat(path, &st) == 0) ? (long)st.st_size : -1;
}

int main(int argc, char** argv) {
    if (argc < 4) { fprintf(stderr, "usage: %s root port log\n", argv[0]); return 2; }
    const char* root = argv[1];
    int port = atoi(argv[2]);
    const char* logPath = argv[3];
    int srv = socket(AF_INET, SOCK_STREAM, 0);
    if (srv < 0) { perror("socket"); return 1; }
    int yes = 1;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons((unsigned short)port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(srv, (struct sockaddr*)&addr, sizeof addr) != 0) { perror("bind"); return 1; }
    if (listen(srv, 16) != 0) { perror("listen"); return 1; }
    FILE* log = fopen(logPath, "a");
    if (log) { fprintf(log, "listening root=%s port=%d\n", root, port); fflush(log); }
    for (;;) {
        int fd = accept(srv, NULL, NULL);
        if (fd < 0) continue;
        char req[4096];
        ssize_t n = recv(fd, req, sizeof(req) - 1, 0);
        if (n <= 0) { close(fd); continue; }
        req[n] = 0;
        char method[16] = {0}, target[2048] = {0};
        sscanf(req, "%15s %2047s", method, target);
        char path[3072];
        const char* rel = target;
        if (rel[0] == '/') rel++;
        if (!strcmp(rel, "")) rel = "wiki.html";
        snprintf(path, sizeof path, "%s/%s", root, rel);
        long size = fileSize(path);
        const char* type = "application/octet-stream";
        const char* dot = strrchr(rel, '.');
        if (dot && !strcmp(dot, ".html")) type = "text/html; charset=utf-8";
        else if (dot && !strcmp(dot, ".gif")) type = "image/gif";
        else if (dot && !strcmp(dot, ".ico")) type = "image/x-icon";
        if (size < 0) {
            const char* notFound = "HTTP/1.0 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            send(fd, notFound, (size_t)strlen(notFound), 0);
            if (log) { fprintf(log, "%s %s -> 404\n", method, target); fflush(log); }
        } else {
            char header[512];
            int hlen = snprintf(header, sizeof header,
                "HTTP/1.0 200 OK\r\nContent-Type: %s\r\nContent-Length: %ld\r\nConnection: close\r\n\r\n",
                type, size);
            send(fd, header, (size_t)hlen, 0);
            FILE* f = fopen(path, "rb");
            if (f) {
                char buf[8192];
                size_t got;
                while ((got = fread(buf, 1, sizeof buf, f)) > 0)
                    send(fd, buf, got, 0);
                fclose(f);
            }
            if (log) { fprintf(log, "%s %s -> 200 %ld\n", method, target, size); fflush(log); }
        }
        close(fd);
    }
}
