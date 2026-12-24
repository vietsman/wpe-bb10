/*
 * Turn the BB10 display on from a root shell.
 *
 * Usage: bb10-display-on [on|off]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <screen/screen.h>

int main(int argc, char** argv)
{
    int mode = (argc > 1 && !strcmp(argv[1], "off")) ? SCREEN_POWER_MODE_OFF : SCREEN_POWER_MODE_ON;
    screen_context_t context = NULL;
    if (screen_create_context(&context, SCREEN_WINDOW_MANAGER_CONTEXT) != 0) {
        printf("context failed\n");
        return 1;
    }
    int count = 0;
    screen_get_context_property_iv(context, SCREEN_PROPERTY_DISPLAY_COUNT, &count);
    if (count <= 0) {
        printf("no displays\n");
        return 1;
    }
    screen_display_t* displays = calloc((size_t)count, sizeof(screen_display_t));
    screen_get_context_property_pv(context, SCREEN_PROPERTY_DISPLAYS, (void**)displays);
    int rc = screen_set_display_property_iv(displays[0], SCREEN_PROPERTY_POWER_MODE, &mode);
    int readback = -1;
    screen_get_display_property_iv(displays[0], SCREEN_PROPERTY_POWER_MODE, &readback);
    int idleTimeout = 3600;
    int idleRc = screen_set_display_property_iv(displays[0], SCREEN_PROPERTY_IDLE_TIMEOUT, &idleTimeout);
    int idleReadback = -1;
    screen_get_display_property_iv(displays[0], SCREEN_PROPERTY_IDLE_TIMEOUT, &idleReadback);
    printf("display power set rc=%d mode=0x%x readback=0x%x idle rc=%d timeout=%d\n",
        rc, mode, readback, idleRc, idleReadback);
    free(displays);
    screen_destroy_context(context);
    return rc;
}
