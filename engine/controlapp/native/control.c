/*
 * Minimal BB10 GLES2 control app.
 *
 * Parent (launched from the home screen): creates its Screen application
 * window and window group, then spawns itself as "child".
 * Child: creates a SCREEN_CHILD_WINDOW joined to the parent's group, renders
 * a cycling clear color with EGL/GLES2 and presents with eglSwapBuffers plus
 * screen_post_window (the BB10 presentation path).
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <process.h>
#include <screen/screen.h>
#include <EGL/egl.h>
#include <GLES2/gl2.h>

static int runRenderer(screen_window_t window, int width, int height, const char* label)
{
    EGLDisplay display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    EGLint major = 0, minor = 0;
    if (!eglInitialize(display, &major, &minor)) {
        fprintf(stderr, "%s: eglInitialize failed 0x%x\n", label, eglGetError());
        return 1;
    }
    EGLint configAttrs[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
        EGL_NONE
    };
    EGLConfig config = NULL;
    EGLint configCount = 0;
    eglChooseConfig(display, configAttrs, &config, 1, &configCount);
    EGLSurface surface = eglCreateWindowSurface(display, config, window, NULL);
    EGLint contextAttrs[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    EGLContext eglContext = eglCreateContext(display, config, EGL_NO_CONTEXT, contextAttrs);
    if (!eglMakeCurrent(display, surface, surface, eglContext)) {
        fprintf(stderr, "%s: makeCurrent failed 0x%x\n", label, eglGetError());
        return 1;
    }
    fprintf(stderr, "%s: GL_RENDERER=%s\n", label, glGetString(GL_RENDERER));

    for (int frame = 0;; ++frame) {
        GLfloat red = (frame / 15) % 3 == 0 ? 1.0f : 0.0f;
        GLfloat green = (frame / 15) % 3 == 1 ? 1.0f : 0.0f;
        GLfloat blue = (frame / 15) % 3 == 2 ? 1.0f : 0.0f;
        glClearColor(red, green, blue, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        eglSwapBuffers(display, surface);
        screen_buffer_t buffers[2] = { NULL, NULL };
        if (screen_get_window_property_pv(window, SCREEN_PROPERTY_RENDER_BUFFERS, (void**)buffers) == 0 && buffers[0]) {
            int dirty[4] = { 0, 0, width, height };
            int rc = screen_post_window(window, buffers[0], 1, dirty, 0);
            if (frame % 30 == 0)
                fprintf(stderr, "%s: frame %d color %d%d%d post rc=%d buffer=%p\n", label, frame, (int)red, (int)green, (int)blue, rc, buffers[0]);
        }
        usleep(33333);
    }
    return 0;
}

static int runChild(void)
{
    screen_context_t context = NULL;
    if (screen_create_context(&context, SCREEN_APPLICATION_CONTEXT) != 0)
        return 1;
    screen_window_t window = NULL;
    if (screen_create_window_type(&window, context, SCREEN_CHILD_WINDOW) != 0)
        return 1;
    if (screen_join_window_group(window, "bbcontrolapp") != 0)
        fprintf(stderr, "child: join failed: %s\n", strerror(errno));
    int size[2] = { 360, 360 };
    int position[2] = { 180, 180 };
    int format = SCREEN_FORMAT_RGBA8888;
    int usage = SCREEN_USAGE_OPENGL_ES2 | SCREEN_USAGE_WRITE;
    int zorder = 5;
    int sensitivity = SCREEN_SENSITIVITY_NEVER;
    int visible = 1;
    screen_set_window_property_iv(window, SCREEN_PROPERTY_SIZE, size);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_POSITION, position);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_FORMAT, &format);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_USAGE, &usage);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_ZORDER, &zorder);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_SENSITIVITY, &sensitivity);
    screen_create_window_buffers(window, 2);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_VISIBLE, &visible);
    fprintf(stderr, "child: window ready pid=%d\n", getpid());
    return runRenderer(window, size[0], size[1], "child");
}

int main(int argc, char** argv)
{
    if (argc > 1 && !strcmp(argv[1], "child"))
        return runChild();

    screen_context_t context = NULL;
    if (screen_create_context(&context, SCREEN_APPLICATION_CONTEXT) != 0) {
        fprintf(stderr, "parent: context failed: %s\n", strerror(errno));
        return 1;
    }
    screen_window_t window = NULL;
    if (screen_create_window_type(&window, context, SCREEN_APPLICATION_WINDOW) != 0) {
        fprintf(stderr, "parent: window failed: %s\n", strerror(errno));
        return 1;
    }
    if (screen_create_window_group(window, "bbcontrolapp") != 0)
        fprintf(stderr, "parent: group failed: %s\n", strerror(errno));
    int size[2] = { 720, 720 };
    int format = SCREEN_FORMAT_RGBA8888;
    int usage = SCREEN_USAGE_OPENGL_ES2 | SCREEN_USAGE_WRITE;
    screen_set_window_property_iv(window, SCREEN_PROPERTY_SIZE, size);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_FORMAT, &format);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_USAGE, &usage);
    screen_create_window_buffers(window, 2);
    int visible = 1;
    screen_set_window_property_iv(window, SCREEN_PROPERTY_VISIBLE, &visible);

    // Spawn the child renderer from this app package.
    char exe[1024];
    if (!_cmdname(exe)) {
        fprintf(stderr, "parent: cannot locate self\n");
        return 1;
    }
    pid_t pid = fork();
    if (pid == 0) {
        execl(exe, exe, "child", (char*)NULL);
        _exit(127);
    }
    fprintf(stderr, "parent: spawned child %d from %s\n", (int)pid, exe);

    // Parent window: static dark background, posted once, so the panel shows
    // whether the child's updates arrive on top.
    screen_buffer_t buffers[2] = { NULL, NULL };
    screen_get_window_property_pv(window, SCREEN_PROPERTY_RENDER_BUFFERS, (void**)buffers);
    void* pixels = NULL;
    int stride = 0;
    screen_get_buffer_property_pv(buffers[0], SCREEN_PROPERTY_POINTER, &pixels);
    screen_get_buffer_property_iv(buffers[0], SCREEN_PROPERTY_STRIDE, &stride);
    if (pixels) {
        memset(pixels, 0x20, (size_t)stride * 720);
        int dirty[4] = { 0, 0, 720, 720 };
        screen_post_window(window, buffers[0], 1, dirty, 0);
    }

    for (;;)
        sleep(3600);
    return 0;
}
