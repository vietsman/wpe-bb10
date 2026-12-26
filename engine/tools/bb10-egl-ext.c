/* Minimal EGL extension probe: no window, just display + extensions. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <dlfcn.h>
#include <screen/screen.h>
#include <EGL/egl.h>

int main(void)
{
    dlopen("libEGL.so.1", RTLD_NOW | RTLD_GLOBAL);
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

    EGLDisplay eglDisplay = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (eglDisplay == EGL_NO_DISPLAY && displays)
        eglDisplay = eglGetDisplay((EGLNativeDisplayType)displays[0]);
    printf("eglGetDisplay=%p no_display=%d\n", (void*)eglDisplay, eglDisplay == EGL_NO_DISPLAY);
    if (eglDisplay == EGL_NO_DISPLAY)
        return 1;
    EGLint major = 0, minor = 0;
    if (!eglInitialize(eglDisplay, &major, &minor)) {
        printf("eglInitialize failed: 0x%x\n", eglGetError());
        return 1;
    }
    const char* ext = eglQueryString(eglDisplay, EGL_EXTENSIONS);
    printf("EGL %d.%d vendor=%s version=%s\n", major, minor,
        eglQueryString(eglDisplay, EGL_VENDOR), eglQueryString(eglDisplay, EGL_VERSION));
    printf("EGL_EXTENSIONS=%s\n", ext ? ext : "(none)");
    printf("ANDROID_native_fence_sync=%d KHR_fence_sync=%d KHR_wait_sync=%d\n",
        ext && strstr(ext, "ANDROID_native_fence_sync") != NULL,
        ext && strstr(ext, "KHR_fence_sync") != NULL,
        ext && strstr(ext, "KHR_wait_sync") != NULL);
    return 0;
}
