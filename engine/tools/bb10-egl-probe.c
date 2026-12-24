/*
 * Root/app EGL probe for BB10.
 *
 * Tries the EGL display acquisition variants used by the stock platform and
 * reports which one initializes, plus the GLES2 strings and a trivial clear.
 *
 * Usage: bb10-egl-probe [default|display|window]
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <screen/screen.h>
#include <EGL/egl.h>
#include <GLES2/gl2.h>

int main(int argc, char** argv)
{
    const char* mode = argc > 1 ? argv[1] : "default";

    screen_context_t context = NULL;
    if (screen_create_context(&context, SCREEN_APPLICATION_CONTEXT) != 0) {
        printf("screen context failed: %s\n", strerror(errno));
        return 1;
    }

    int displayCount = 0;
    screen_get_context_property_iv(context, SCREEN_PROPERTY_DISPLAY_COUNT, &displayCount);
    screen_display_t* displays = displayCount > 0
        ? calloc((size_t)displayCount, sizeof(screen_display_t)) : NULL;
    if (displays)
        screen_get_context_property_pv(context, SCREEN_PROPERTY_DISPLAYS, (void**)displays);
    printf("displays=%d first=%p\n", displayCount, displays ? (void*)displays[0] : NULL);

    EGLNativeDisplayType nativeDisplay = EGL_DEFAULT_DISPLAY;
    if (displays && !strcmp(mode, "display"))
        nativeDisplay = (EGLNativeDisplayType)displays[0];

    EGLDisplay eglDisplay = eglGetDisplay(nativeDisplay);
    printf("mode=%s native=%p eglGetDisplay=%p (no_display=%d)\n",
        mode, (void*)nativeDisplay, (void*)eglDisplay, eglDisplay == EGL_NO_DISPLAY);
    if (eglDisplay == EGL_NO_DISPLAY && nativeDisplay != EGL_DEFAULT_DISPLAY)
        eglDisplay = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (eglDisplay == EGL_NO_DISPLAY) {
        printf("no EGL display, error 0x%x\n", eglGetError());
        return 1;
    }

    EGLint major = 0, minor = 0;
    if (!eglInitialize(eglDisplay, &major, &minor)) {
        printf("eglInitialize failed: 0x%x\n", eglGetError());
        return 1;
    }
    printf("EGL_EXTENSIONS=%s\n", eglQueryString(eglDisplay, EGL_EXTENSIONS) ? eglQueryString(eglDisplay, EGL_EXTENSIONS) : "(none)");
    printf("EGL %d.%d vendor=%s version=%s\n", major, minor,
        eglQueryString(eglDisplay, EGL_VENDOR), eglQueryString(eglDisplay, EGL_VERSION));

    EGLint configAttributes[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
        EGL_NONE
    };
    EGLConfig config = NULL;
    EGLint configCount = 0;
    if (!eglChooseConfig(eglDisplay, configAttributes, &config, 1, &configCount)) {
        printf("eglChooseConfig failed: 0x%x\n", eglGetError());
        return 1;
    }
    printf("configs=%d config=%p\n", configCount, (void*)config);

    /* A Screen window is the native window for EGL. */
    screen_window_t window = NULL;
    screen_create_window_type(&window, context, SCREEN_APPLICATION_WINDOW);
    int size[2] = { 720, 720 };
    int format = SCREEN_FORMAT_RGBA8888;
    int usage = SCREEN_USAGE_OPENGL_ES2 | SCREEN_USAGE_WRITE;
    screen_set_window_property_iv(window, SCREEN_PROPERTY_SIZE, size);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_FORMAT, &format);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_USAGE, &usage);
    screen_create_window_buffers(window, 2);

    EGLSurface surface = eglCreateWindowSurface(eglDisplay, config, window, NULL);
    printf("eglCreateWindowSurface=%p error=0x%x\n", (void*)surface,
        surface == EGL_NO_SURFACE ? eglGetError() : 0);
    if (surface == EGL_NO_SURFACE)
        return 1;

    EGLint contextAttributes[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    EGLContext eglContext = eglCreateContext(eglDisplay, config, EGL_NO_CONTEXT, contextAttributes);
    printf("eglCreateContext=%p error=0x%x\n", (void*)eglContext,
        eglContext == EGL_NO_CONTEXT ? eglGetError() : 0);
    if (!eglMakeCurrent(eglDisplay, surface, surface, eglContext)) {
        printf("eglMakeCurrent failed: 0x%x\n", eglGetError());
        return 1;
    }

    printf("GL_RENDERER=%s\n", glGetString(GL_RENDERER));
    printf("GL vendor=%s renderer=%s version=%s\n",
        (const char*)glGetString(GL_VENDOR),
        (const char*)glGetString(GL_RENDERER),
        (const char*)glGetString(GL_VERSION));
    glClearColor(0.0f, 1.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    printf("glGetError=0x%x\n", glGetError());
    eglSwapBuffers(eglDisplay, surface);
    printf("EGL probe done\n");
    return 0;
}
