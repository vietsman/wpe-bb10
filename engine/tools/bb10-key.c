/*
 * Inject a key press/release into the focused BB10 window (root only).
 *
 * Usage: bb10-key [keysym]
 */
#include <stdio.h>
#include <stdlib.h>

#include <screen/screen.h>

int main(int argc, char** argv)
{
    int keysym = argc > 1 ? (int)strtol(argv[1], NULL, 0) : 0x61; /* 'a' */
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

    screen_event_t event = NULL;
    screen_create_event(&event);
    int type = SCREEN_EVENT_KEYBOARD;
    int flags = SCREEN_FLAG_KEY_DOWN;
    int cap = 0, scan = 0, modifiers = 0;
    screen_set_event_property_iv(event, SCREEN_PROPERTY_TYPE, &type);
    screen_set_event_property_iv(event, SCREEN_PROPERTY_KEY_FLAGS, &flags);
    screen_set_event_property_iv(event, SCREEN_PROPERTY_KEY_SYM, &keysym);
    screen_set_event_property_iv(event, SCREEN_PROPERTY_KEY_CAP, &cap);
    screen_set_event_property_iv(event, SCREEN_PROPERTY_KEY_SCAN, &scan);
    screen_set_event_property_iv(event, SCREEN_PROPERTY_KEY_MODIFIERS, &modifiers);
    int rc = screen_inject_event(displays[0], event);
    printf("key down 0x%x rc=%d\n", keysym, rc);

    flags = 0;
    screen_set_event_property_iv(event, SCREEN_PROPERTY_KEY_FLAGS, &flags);
    rc = screen_inject_event(displays[0], event);
    printf("key up 0x%x rc=%d\n", keysym, rc);

    screen_destroy_event(event);
    free(displays);
    screen_destroy_context(context);
    return 0;
}
