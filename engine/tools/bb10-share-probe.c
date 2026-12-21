/*
 * BB10 cross-process EGLImage sharing probe.
 *
 *   bb10-share-probe producer   creates a red texture, shares it, writes the
 *                               handle to shared-handle.txt, keeps it alive
 *   bb10-share-probe consumer   joins the producer's Screen group, imports the
 *                               handle and reads the pixel back
 *   bb10-share-probe native     wraps a Screen render buffer in an EGLImage,
 *                               shares and re-imports it in one process
 *
 * Primitive for a zero-copy WPE transport on BB10: the Adreno 225 has no
 * EGL_EXT_image_dma_buf_import but does have EGL_QNX_shared_image.
 */
#include <dlfcn.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <screen/screen.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>

#ifndef EGL_SHARED_IMAGE_QNX
#define EGL_SHARED_IMAGE_QNX 0x3170
#endif
#ifndef EGL_GL_TEXTURE_2D_KHR
#define EGL_GL_TEXTURE_2D_KHR 0x30B1
#endif
#ifndef EGL_IMAGE_PRESERVED_KHR
#define EGL_IMAGE_PRESERVED_KHR 0x30D2
#endif
#ifndef EGL_NATIVE_BUFFER_QNX
#define EGL_NATIVE_BUFFER_QNX 0x3130
#endif
#define HANDLE_FILE "/accounts/1000/shared/misc/bb10-wpe/shared-handle.txt"
#define GROUP_NAME "bb10share"

typedef void* EGLSharedImageQNX;
typedef EGLSharedImageQNX (*ShareImageFn)(EGLDisplay, EGLImageKHR, const EGLint*);

static void* getProcAddress(const char* name)
{
    void* proc = (void*)eglGetProcAddress(name);
    if (!proc)
        proc = dlsym(RTLD_DEFAULT, name);
    return proc;
}

static EGLDisplay s_display;
static EGLContext s_context;
static screen_window_t s_window;

static int setupEGL(int joinGroup)
{
    s_display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (s_display == EGL_NO_DISPLAY) {
        printf("no EGL display: 0x%x\n", eglGetError());
        return 0;
    }
    if (!eglInitialize(s_display, NULL, NULL)) {
        printf("eglInitialize failed: 0x%x\n", eglGetError());
        return 0;
    }
    EGLint configAttrs[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE
    };
    EGLConfig config = NULL;
    EGLint configCount = 0;
    if (!eglChooseConfig(s_display, configAttrs, &config, 1, &configCount) || !configCount) {
        printf("eglChooseConfig failed: 0x%x\n", eglGetError());
        return 0;
    }

    screen_context_t screenContext = NULL;
    screen_window_t window = NULL;
    screen_create_context(&screenContext, SCREEN_APPLICATION_CONTEXT);
    screen_create_window_type(&window, screenContext,
        joinGroup ? SCREEN_CHILD_WINDOW : SCREEN_APPLICATION_WINDOW);
    if (joinGroup) {
        if (screen_join_window_group(window, GROUP_NAME) != 0) {
            printf("join group failed: %s\n", strerror(errno));
            return 0;
        }
    } else {
        if (screen_create_window_group(window, GROUP_NAME) != 0) {
            printf("create group failed: %s\n", strerror(errno));
            return 0;
        }
    }
    int windowSize[2] = { 64, 64 };
    int format = SCREEN_FORMAT_RGBA8888;
    int usage = SCREEN_USAGE_OPENGL_ES2 | SCREEN_USAGE_WRITE;
    screen_set_window_property_iv(window, SCREEN_PROPERTY_SIZE, windowSize);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_FORMAT, &format);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_USAGE, &usage);
    screen_create_window_buffers(window, 1);
    s_window = window;

    EGLSurface surface = eglCreateWindowSurface(s_display, config, window, NULL);
    EGLint contextAttrs[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    s_context = eglCreateContext(s_display, config, EGL_NO_CONTEXT, contextAttrs);
    if (surface == EGL_NO_SURFACE || s_context == EGL_NO_CONTEXT
        || !eglMakeCurrent(s_display, surface, surface, s_context)) {
        printf("context setup failed: 0x%x\n", eglGetError());
        return 0;
    }
    return 1;
}

static void readPixel(const char* label, GLuint texture)
{
    GLuint fbo = 0;
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
    unsigned char pixel[4] = { 0, 0, 0, 0 };
    glReadPixels(32, 32, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
    printf("%s fbo=0x%x pixel=%d,%d,%d,%d err=0x%x\n", label,
        glCheckFramebufferStatus(GL_FRAMEBUFFER),
        pixel[0], pixel[1], pixel[2], pixel[3], glGetError());
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

static int producer(void)
{
    if (!setupEGL(0))
        return 1;
    printf("producer GL %s / %s\n", (const char*)glGetString(GL_VERSION),
        (const char*)glGetString(GL_RENDERER));

    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    GLuint fbo = 0;
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
    glClearColor(1.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glFinish();
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    PFNEGLCREATEIMAGEKHRPROC createImage = (PFNEGLCREATEIMAGEKHRPROC)getProcAddress("eglCreateImageKHR");
    ShareImageFn shareImage = (ShareImageFn)getProcAddress("eglShareImageQNX");
    EGLint imageAttrs[] = { EGL_IMAGE_PRESERVED_KHR, EGL_TRUE, EGL_NONE };
    EGLImageKHR image = createImage(s_display, s_context, EGL_GL_TEXTURE_2D_KHR,
        (EGLClientBuffer)(uintptr_t)texture, imageAttrs);
    printf("producer image=%p err=0x%x\n", (void*)image, eglGetError());
    EGLSharedImageQNX shared = image ? shareImage(s_display, image, NULL) : NULL;
    printf("producer shared=%p err=0x%x\n", shared, eglGetError());

    FILE* file = fopen(HANDLE_FILE, "w");
    if (file) {
        fprintf(file, "%p\n", shared);
        fclose(file);
    }
    sleep(20);
    return shared ? 0 : 1;
}

static int consumer(void)
{
    if (!setupEGL(1))
        return 1;
    EGLSharedImageQNX shared = NULL;
    FILE* file = fopen(HANDLE_FILE, "r");
    if (!file) {
        printf("consumer: no handle file\n");
        return 1;
    }
    if (fscanf(file, "%p", &shared) != 1 || !shared) {
        fclose(file);
        printf("consumer: no shared handle\n");
        return 1;
    }
    fclose(file);
    printf("consumer shared=%p\n", shared);

    PFNEGLCREATEIMAGEKHRPROC createImage = (PFNEGLCREATEIMAGEKHRPROC)getProcAddress("eglCreateImageKHR");
    PFNGLEGLIMAGETARGETTEXTURE2DOESPROC imageTargetTexture = (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)getProcAddress("glEGLImageTargetTexture2DOES");
    EGLint imageAttrs[] = { EGL_IMAGE_PRESERVED_KHR, EGL_TRUE, EGL_NONE };
    EGLImageKHR image = createImage(s_display, s_context, EGL_SHARED_IMAGE_QNX, (EGLClientBuffer)shared, imageAttrs);
    printf("consumer image=%p err=0x%x\n", (void*)image, eglGetError());
    if (!image)
        return 1;

    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    imageTargetTexture(GL_TEXTURE_2D, image);
    readPixel("consumer", texture);
    return 0;
}

/* Screen render buffer -> EGLImage -> share -> re-import, one process. */
static int native(void)
{
    if (!setupEGL(0))
        return 1;
    screen_buffer_t screenBuffer = NULL;
    screen_get_window_property_pv(s_window, SCREEN_PROPERTY_RENDER_BUFFERS, (void**)&screenBuffer);
    printf("native screen buffer=%p\n", (void*)screenBuffer);

    PFNEGLCREATEIMAGEKHRPROC createImage = (PFNEGLCREATEIMAGEKHRPROC)getProcAddress("eglCreateImageKHR");
    ShareImageFn shareImage = (ShareImageFn)getProcAddress("eglShareImageQNX");
    PFNGLEGLIMAGETARGETTEXTURE2DOESPROC imageTargetTexture = (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)getProcAddress("glEGLImageTargetTexture2DOES");
    EGLint imageAttrs[] = { EGL_IMAGE_PRESERVED_KHR, EGL_TRUE, EGL_NONE };
    EGLImageKHR image = createImage(s_display, s_context, EGL_NATIVE_BUFFER_QNX, (EGLClientBuffer)screenBuffer, imageAttrs);
    printf("native image=%p err=0x%x\n", (void*)image, eglGetError());
    if (!image)
        return 1;
    EGLSharedImageQNX shared = shareImage(s_display, image, NULL);
    printf("native shared=%p err=0x%x\n", shared, eglGetError());
    if (!shared)
        return 1;
    EGLImageKHR image2 = createImage(s_display, s_context, EGL_SHARED_IMAGE_QNX, (EGLClientBuffer)shared, imageAttrs);
    printf("native image2=%p err=0x%x\n", (void*)image2, eglGetError());
    if (!image2)
        return 1;
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    imageTargetTexture(GL_TEXTURE_2D, image2);
    readPixel("native", texture);
    return 0;
}

int main(int argc, char** argv)
{
    const char* mode = argc > 1 ? argv[1] : "producer";
    if (!strcmp(mode, "consumer"))
        return consumer();
    if (!strcmp(mode, "native"))
        return native();
    return producer();
}
