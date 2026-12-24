/*
 * Minimal Screen + EGL presentation test.
 *
 * Usage: bb10-egltest <variant>
 *   0: window with Screen buffers, EGL window surface, clear, swap
 *   1: window without Screen buffers, EGL window surface, clear, swap
 *   2: like 1 plus screen_post_window after swap
 *   3: like 0 plus screen_post_window after swap
 *
 * Prints the GL_RENDERER and the EGL/Screen return codes.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <screen/screen.h>
#include <EGL/egl.h>
#include <GLES2/gl2.h>

int main(int argc, char** argv)
{
    int variant = argc > 1 ? atoi(argv[1]) : 0;
    int withBuffers = variant == 0 || variant == 3;
    int withPost = variant == 2 || variant == 3;

    screen_context_t context = NULL;
    if (screen_create_context(&context, SCREEN_APPLICATION_CONTEXT) != 0) {
        printf("screen context failed: %s\n", strerror(errno));
        return 1;
    }
    screen_window_t window = NULL;
    if (screen_create_window_type(&window, context, SCREEN_APPLICATION_WINDOW) != 0) {
        printf("window failed: %s\n", strerror(errno));
        return 1;
    }
    const char* group = getenv("BB10_TEST_GROUP");
    if (group && screen_create_window_group(window, group) != 0)
        printf("group failed: %s\n", strerror(errno));
    int size[2] = { 720, 720 };
    int format = SCREEN_FORMAT_RGBA8888;
    int usage = SCREEN_USAGE_OPENGL_ES2 | SCREEN_USAGE_WRITE;
    screen_set_window_property_iv(window, SCREEN_PROPERTY_SIZE, size);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_FORMAT, &format);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_USAGE, &usage);
    if (withBuffers)
        screen_create_window_buffers(window, 2);
    int visible = 1;
    screen_set_window_property_iv(window, SCREEN_PROPERTY_VISIBLE, &visible);

    if (variant == 4 || variant == 5) {
        // Post an initial green buffer before EGL takes the window over.
        screen_buffer_t buffers[2] = { NULL, NULL };
        screen_get_window_property_pv(window, SCREEN_PROPERTY_RENDER_BUFFERS, (void**)buffers);
        void* pixels = NULL; int stride = 0;
        screen_get_buffer_property_pv(buffers[0], SCREEN_PROPERTY_POINTER, &pixels);
        screen_get_buffer_property_iv(buffers[0], SCREEN_PROPERTY_STRIDE, &stride);
        if (pixels) memset(pixels, 0x00ff00ff, (size_t)stride * 720);
        int dirty[4] = { 0, 0, 720, 720 };
        int rc = screen_post_window(window, buffers[0], 1, dirty, 0);
        printf("initial post rc=%d\n", rc);
    }

    EGLDisplay display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    EGLint major = 0, minor = 0;
    if (!eglInitialize(display, &major, &minor)) {
        printf("eglInitialize failed 0x%x\n", eglGetError());
        return 1;
    }
    EGLint configAttrs[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
        EGL_NONE
    };
    EGLConfig config = NULL;
    EGLint count = 0;
    eglChooseConfig(display, configAttrs, &config, 1, &count);
    EGLSurface surface = eglCreateWindowSurface(display, config, window, NULL);
    printf("surface=%p err=0x%x\n", surface, eglGetError());
    EGLint contextAttrs[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    EGLContext eglContext = eglCreateContext(display, config, EGL_NO_CONTEXT, contextAttrs);
    printf("context=%p err=0x%x\n", eglContext, eglGetError());
    if (!eglMakeCurrent(display, surface, surface, eglContext)) {
        printf("makeCurrent failed 0x%x\n", eglGetError());
        return 1;
    }
    printf("GL_RENDERER=%s\n", glGetString(GL_RENDERER));
    glClearColor(1.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glFinish();
    EGLBoolean swapped = eglSwapBuffers(display, surface);
    printf("swap=%d err=0x%x\n", (int)swapped, eglGetError());
    if (withPost) {
        screen_buffer_t buffers[2] = { NULL, NULL };
        screen_get_window_property_pv(window, SCREEN_PROPERTY_RENDER_BUFFERS, (void**)buffers);
        int dirty[4] = { 0, 0, 720, 720 };
        int rc = screen_post_window(window, buffers[0], 1, dirty, 0);
        printf("post rc=%d errno=%d buffer=%p\n", rc, rc ? errno : 0, buffers[0]);
    }
    printf("done - screen should be red\n");
    sleep(20);
    return 0;
}
