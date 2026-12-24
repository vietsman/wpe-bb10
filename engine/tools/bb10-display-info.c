/*
 * Print BB10 display properties (root shell diagnostic).
 *
 * Usage: bb10-display-info
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <screen/screen.h>

int main(void)
{
    screen_context_t context = NULL;
    if (screen_create_context(&context, SCREEN_WINDOW_MANAGER_CONTEXT) != 0) {
        printf("context failed: %s\n", strerror(errno));
        return 1;
    }
    int count = 0;
    screen_get_context_property_iv(context, SCREEN_PROPERTY_DISPLAY_COUNT, &count);
    printf("displays=%d\n", count);
    if (count <= 0)
        return 1;
    screen_display_t* displays = calloc((size_t)count, sizeof(screen_display_t));
    screen_get_context_property_pv(context, SCREEN_PROPERTY_DISPLAYS, (void**)displays);
    for (int i = 0; i < count; ++i) {
        int size[2] = { 0, 0 };
        int physical[2] = { 0, 0 };
        int power = -1;
        int idle = -1;
        int mode = -1;
        screen_get_display_property_iv(displays[i], SCREEN_PROPERTY_SIZE, size);
        screen_get_display_property_iv(displays[i], SCREEN_PROPERTY_PHYSICAL_SIZE, physical);
        screen_get_display_property_iv(displays[i], SCREEN_PROPERTY_POWER_MODE, &power);
        screen_get_display_property_iv(displays[i], SCREEN_PROPERTY_IDLE_STATE, &idle);
        screen_get_display_property_iv(displays[i], SCREEN_PROPERTY_MODE, &mode);
        printf("display %d: size=%dx%d physical=%dx%d power=0x%x idle=%d mode=%d\n",
            i, size[0], size[1], physical[0], physical[1], power, idle, mode);
    }
    free(displays);
    screen_destroy_context(context);
    return 0;
}
