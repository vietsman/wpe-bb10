/*
 * BB10 direct-render proof: a renderer process owns a GLES2 Screen window
 * inside another process's window group.
 *
 *   bb10-direct-render host  <group>   creates the group, posts a background,
 *                                      waits for child windows, prints them
 *   bb10-direct-render child <group>   joins the group, creates a GLES2 child
 *                                      window, renders and posts a frame
 *
 * This is the platform primitive for letting the WPE WebProcess render
 * directly into the shell's Screen group instead of transporting buffers.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <screen/screen.h>
#include <EGL/egl.h>
#include <GLES2/gl2.h>

static int host(const char* group)
{
    screen_context_t context = NULL;
    screen_window_t window = NULL;
    if (screen_create_context(&context, SCREEN_APPLICATION_CONTEXT) != 0)
        return 1;
    if (screen_create_window_type(&window, context, SCREEN_APPLICATION_WINDOW) != 0)
        return 1;
    if (screen_create_window_group(window, group) != 0) {
        printf("host: create group '%s' failed: %s\n", group, strerror(errno));
        return 1;
    }
    int size[2] = { 720, 720 };
    int format = SCREEN_FORMAT_RGBA8888;
    int usage = SCREEN_USAGE_WRITE;
    int zorder = 0;
    int sensitivity = SCREEN_SENSITIVITY_NEVER;
    screen_set_window_property_iv(window, SCREEN_PROPERTY_SIZE, size);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_FORMAT, &format);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_USAGE, &usage);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_ZORDER, &zorder);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_SENSITIVITY, &sensitivity);
    screen_create_window_buffers(window, 1);
    screen_buffer_t buffer = NULL;
    screen_get_window_property_pv(window, SCREEN_PROPERTY_RENDER_BUFFERS, (void**)&buffer);
    void* pixels = NULL;
    int stride = 0;
    screen_get_buffer_property_pv(buffer, SCREEN_PROPERTY_POINTER, &pixels);
    screen_get_buffer_property_iv(buffer, SCREEN_PROPERTY_STRIDE, &stride);
    if (pixels) {
        for (int y = 0; y < 720; ++y)
            memset((char*)pixels + (size_t)y * stride, 0x40, (size_t)720 * 4);
    }
    int dirty[4] = { 0, 0, 720, 720 };
    screen_post_window(window, buffer, 1, dirty, 0);
    int visible = 1;
    screen_set_window_property_iv(window, SCREEN_PROPERTY_VISIBLE, &visible);
    printf("host: group '%s' created, window=%p\n", group, (void*)window);
    fflush(stdout);

    /* Report child windows created by other processes in this group. */
    for (int i = 0; i < 1200; ++i) {
        screen_event_t event = NULL;
        screen_create_event(&event);
        if (screen_get_event(context, event, 500000000) == 0) {
            int type = 0;
            screen_get_event_property_iv(event, SCREEN_PROPERTY_TYPE, &type);
            if (type == SCREEN_EVENT_CREATE) {
                screen_window_t childWindow = NULL;
                screen_get_event_property_pv(event, SCREEN_PROPERTY_WINDOW, (void**)&childWindow);
                char id[128] = "";
                if (childWindow)
                    screen_get_window_property_cv(childWindow, SCREEN_PROPERTY_ID_STRING, sizeof id, id);
                printf("host: child window %p id='%s'\n", (void*)childWindow, id);
                fflush(stdout);
                if (childWindow) {
                    sleep(3);
                    screen_buffer_t childBuffer = NULL;
                    screen_get_window_property_pv(childWindow, SCREEN_PROPERTY_RENDER_BUFFERS, (void**)&childBuffer);
                    int rect[4] = { 0, 0, 720, 720 };
                    if (childBuffer && screen_read_window(childWindow, childBuffer, 1, rect, 0) == 0) {
                        void* childPixels = NULL;
                        int childStride = 0;
                        screen_get_buffer_property_pv(childBuffer, SCREEN_PROPERTY_POINTER, &childPixels);
                        screen_get_buffer_property_iv(childBuffer, SCREEN_PROPERTY_STRIDE, &childStride);
                        FILE* dump = fopen("/accounts/1000/shared/misc/bb10-wpe/child.ppm", "wb");
                        if (dump && childPixels && childStride > 0) {
                            fprintf(dump, "P6\n720 720\n255\n");
                            for (int row = 0; row < 720; ++row) {
                                const unsigned char* src = (const unsigned char*)childPixels + (size_t)row * childStride;
                                for (int col = 0; col < 720; ++col) {
                                    unsigned char rgb[3] = { src[col * 4 + 0], src[col * 4 + 1], src[col * 4 + 2] };
                                    fwrite(rgb, 1, 3, dump);
                                }
                            }
                            fclose(dump);
                            printf("host: child buffer dumped\n");
                            fflush(stdout);
                        }
                    } else
                        printf("host: child buffer read failed\n");
                }
            }
        }
        screen_destroy_event(event);
    }
    return 0;
}

static int child(const char* group)
{
    screen_context_t context = NULL;
    screen_window_t window = NULL;
    if (screen_create_context(&context, SCREEN_APPLICATION_CONTEXT) != 0)
        return 1;
    if (screen_create_window_type(&window, context, SCREEN_CHILD_WINDOW) != 0)
        return 1;
    if (screen_join_window_group(window, group) != 0) {
        printf("child: join '%s' failed: %s\n", group, strerror(errno));
        return 1;
    }
    int size[2] = { 720, 690 };
    int format = SCREEN_FORMAT_RGBA8888;
    int usage = SCREEN_USAGE_OPENGL_ES2 | SCREEN_USAGE_WRITE;
    int zorder = 1;
    screen_set_window_property_iv(window, SCREEN_PROPERTY_SIZE, size);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_FORMAT, &format);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_USAGE, &usage);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_ZORDER, &zorder);
    screen_create_window_buffers(window, 2);

    EGLDisplay display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (display == EGL_NO_DISPLAY || !eglInitialize(display, NULL, NULL)) {
        printf("child: no EGL display: 0x%x\n", eglGetError());
        return 1;
    }
    EGLint configAttrs[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE
    };
    EGLConfig config = NULL;
    EGLint configCount = 0;
    eglChooseConfig(display, configAttrs, &config, 1, &configCount);
    EGLSurface surface = eglCreateWindowSurface(display, config, window, NULL);
    EGLint contextAttrs[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    EGLContext eglContext = eglCreateContext(display, config, EGL_NO_CONTEXT, contextAttrs);
    if (surface == EGL_NO_SURFACE || eglContext == EGL_NO_CONTEXT
        || !eglMakeCurrent(display, surface, surface, eglContext)) {
        printf("child: EGL setup failed: 0x%x\n", eglGetError());
        return 1;
    }
    printf("child: GL %s / %s\n", (const char*)glGetString(GL_VERSION),
        (const char*)glGetString(GL_RENDERER));
    glClearColor(0.0f, 1.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    eglSwapBuffers(display, surface);
    printf("child: rendered and swapped glError=0x%x\n", glGetError());

    int visible = 1;
    screen_set_window_property_iv(window, SCREEN_PROPERTY_VISIBLE, &visible);
    sleep(10);
    return 0;
}

int main(int argc, char** argv)
{
    if (argc < 3) {
        printf("usage: %s host|child <group>\n", argv[0]);
        return 2;
    }
    return !strcmp(argv[1], "child") ? child(argv[2]) : host(argv[2]);
}
