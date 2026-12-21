/*
 * Show or hide the BB10 virtual keyboard (root shell diagnostic).
 *
 * Usage: bb10-vkb [show|hide]
 */
#include <stdio.h>
#include <string.h>

#include <bps/bps.h>
#include <bps/virtualkeyboard.h>

int main(int argc, char** argv)
{
    bps_initialize();
    if (argc > 1 && !strcmp(argv[1], "hide")) {
        virtualkeyboard_hide();
        printf("virtualkeyboard_hide\n");
    } else {
        virtualkeyboard_show();
        printf("virtualkeyboard_show\n");
    }
    bps_get_event(NULL, 100);
    bps_shutdown();
    return 0;
}
