/*
 * Test Screen API visibility semantics for a child window in a group.
 * Usage: bb10-vis-test [group]
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <screen/screen.h>

int main(int argc, char** argv)
{
    const char* group = argc > 1 ? argv[1] : "bbdebugapp";
    screen_context_t ctx = NULL;
    screen_window_t win = NULL;
    int rc;

    rc = screen_create_context(&ctx, SCREEN_APPLICATION_CONTEXT);
    printf("create_context rc=%d errno=%d (%s)\n", rc, errno, strerror(errno));
    if (rc != 0)
        return 1;

    rc = screen_create_window_type(&win, ctx, SCREEN_CHILD_WINDOW);
    printf("create_window rc=%d errno=%d (%s)\n", rc, errno, strerror(errno));
    if (rc != 0)
        return 1;

    int format = SCREEN_FORMAT_RGBA8888;
    int usage = SCREEN_USAGE_WRITE;
    int sens = SCREEN_SENSITIVITY_NEVER;
    int idle = SCREEN_IDLE_MODE_KEEP_AWAKE;
    screen_set_window_property_iv(win, SCREEN_PROPERTY_FORMAT, &format);
    screen_set_window_property_iv(win, SCREEN_PROPERTY_USAGE, &usage);
    screen_set_window_property_iv(win, SCREEN_PROPERTY_SENSITIVITY, &sens);
    screen_set_window_property_iv(win, SCREEN_PROPERTY_IDLE_MODE, &idle);

    rc = screen_join_window_group(win, group);
    printf("join_group(%s) rc=%d errno=%d (%s)\n", group, rc, errno, strerror(errno));

    int size[2] = { 300, 300 };
    int pos[2] = { 200, 200 };
    int z = 50;
    int vis = 1;
    screen_set_window_property_iv(win, SCREEN_PROPERTY_SIZE, size);
    screen_set_window_property_iv(win, SCREEN_PROPERTY_BUFFER_SIZE, size);
    screen_set_window_property_iv(win, SCREEN_PROPERTY_POSITION, pos);
    rc = screen_set_window_property_iv(win, SCREEN_PROPERTY_ZORDER, &z);
    printf("set zorder rc=%d errno=%d\n", rc, errno);
    rc = screen_set_window_property_iv(win, SCREEN_PROPERTY_VISIBLE, &vis);
    printf("set visible=1 rc=%d errno=%d (%s)\n", rc, errno, strerror(errno));

    rc = screen_create_window_buffers(win, 2);
    printf("create_buffers rc=%d errno=%d (%s)\n", rc, errno, strerror(errno));
    screen_buffer_t buf = NULL;
    rc = screen_get_window_property_pv(win, SCREEN_PROPERTY_RENDER_BUFFERS, (void**)&buf);
    printf("get buffers rc=%d buf=%p\n", rc, (void*)buf);
    if (buf) {
        int attribs[] = { SCREEN_BLIT_COLOR, 0xffff0000,
            SCREEN_BLIT_DESTINATION_X, 0, SCREEN_BLIT_DESTINATION_Y, 0,
            SCREEN_BLIT_DESTINATION_WIDTH, 300, SCREEN_BLIT_DESTINATION_HEIGHT, 300,
            SCREEN_BLIT_END };
        rc = screen_fill(ctx, buf, attribs);
        printf("fill rc=%d errno=%d\n", rc, errno);
        int dirty[4] = { 0, 0, 300, 300 };
        rc = screen_post_window(win, buf, 1, dirty, 0);
        printf("post rc=%d errno=%d\n", rc, errno);
    }
    sleep(4);
    vis = 0;
    rc = screen_set_window_property_iv(win, SCREEN_PROPERTY_VISIBLE, &vis);
    printf("set visible=0 rc=%d errno=%d (%s)\n", rc, errno, strerror(errno));
    int readback = -1;
    rc = screen_get_window_property_iv(win, SCREEN_PROPERTY_VISIBLE, &readback);
    printf("get visible rc=%d value=%d errno=%d\n", rc, readback, errno);
    sleep(4);
    screen_destroy_window(win);
    screen_destroy_context(ctx);
    return 0;
}
