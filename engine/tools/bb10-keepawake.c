#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <screen/screen.h>

int main(int argc, char** argv)
{
    long long timeout = argc > 1 ? atoll(argv[1]) : 3600;
    screen_context_t context = NULL;
    if (screen_create_context(&context, SCREEN_WINDOW_MANAGER_CONTEXT) != 0) {
        printf("context failed: %s\n", strerror(errno));
        return 1;
    }
    int count = 0;
    screen_get_context_property_iv(context, SCREEN_PROPERTY_DISPLAY_COUNT, &count);
    if (count <= 0) { printf("no displays\n"); return 1; }
    screen_display_t* displays = calloc((size_t)count, sizeof(screen_display_t));
    screen_get_context_property_pv(context, SCREEN_PROPERTY_DISPLAYS, (void**)displays);
    long long old = -999, readback = -999;
    errno = 0;
    int gr = screen_get_display_property_llv(displays[0], SCREEN_PROPERTY_IDLE_TIMEOUT, &old);
    int ge = errno;
    errno = 0;
    int sr = screen_set_display_property_llv(displays[0], SCREEN_PROPERTY_IDLE_TIMEOUT, &timeout);
    int se = errno;
    errno = 0;
    int rr = screen_get_display_property_llv(displays[0], SCREEN_PROPERTY_IDLE_TIMEOUT, &readback);
    int re = errno;
    printf("get rc=%d errno=%d old=%lld; set rc=%d errno=%d val=%lld; readback rc=%d errno=%d val=%lld\n",
        gr, ge, old, sr, se, timeout, rr, re, readback);
    free(displays);
    screen_destroy_context(context);
    return sr;
}
