#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/time.h>

static void on_alarm(int sig) { (void)sig; const char m[] = "TIMEOUT(5s)\n"; write(2, m, sizeof m - 1); _exit(124); }

int main(int argc, char** argv) {
    signal(SIGALRM, on_alarm);
    struct addrinfo hints;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    for (int i = 1; i < argc; ++i) {
        printf("%s ", argv[i]);
        fflush(stdout);
        struct timeval t0, t1;
        gettimeofday(&t0, NULL);
        alarm(5);
        struct addrinfo* res = NULL;
        int rc = getaddrinfo(argv[i], NULL, &hints, &res);
        alarm(0);
        gettimeofday(&t1, NULL);
        long ms = (t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_usec - t0.tv_usec) / 1000;
        int n = 0;
        for (struct addrinfo* ai = res; ai; ai = ai->ai_next) ++n;
        printf("rc=%d n=%d ms=%ld%s%s\n", rc, n, ms, rc ? " err=" : "",
            rc ? gai_strerror(rc) : "");
        fflush(stdout);
        if (res) freeaddrinfo(res);
    }
    return 0;
}
