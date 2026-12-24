/*
 * Copyright (C) 2023 Igalia S.L.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "config.h"
#include <stdlib.h>
#include <errno.h>
#include <epoxy/egl.h>
#include <screen/screen.h>
#include "AcceleratedSurface.h"

#if USE(COORDINATED_GRAPHICS)
#include "WebPage.h"
#include "WebProcess.h"
#include <WebCore/BitmapTexture.h>
#include <WebCore/FontRenderOptions.h>
#include <WebCore/GLContext.h>
#include <WebCore/GLFence.h>
#include <WebCore/Page.h>
#include <WebCore/PlatformDisplay.h>
#include <WebCore/Region.h>
#include <WebCore/Settings.h>
#include <WebCore/ShareableBitmap.h>
#include <array>
#include <fcntl.h>
#include <unistd.h>
#include <wtf/SafeStrerror.h>
#include <wtf/SystemTracing.h>
#include <wtf/TZoneMallocInlines.h>

WTF_IGNORE_WARNINGS_IN_THIRD_PARTY_CODE_BEGIN
#include <skia/core/SkCanvas.h>
#include <skia/core/SkColorSpace.h>
#include <skia/gpu/ganesh/GrBackendSurface.h>
#include <skia/gpu/ganesh/SkSurfaceGanesh.h>
#include <skia/gpu/ganesh/gl/GrGLBackendSurface.h>
WTF_IGNORE_WARNINGS_IN_THIRD_PARTY_CODE_END

#if PLATFORM(GTK) || ENABLE(WPE_PLATFORM)
#include "AcceleratedBackingStoreMessages.h"
#include "AcceleratedSurfaceMessages.h"
#include <WebCore/DMABufBuffer.h>
#include <epoxy/egl.h>
#endif

#if USE(LIBEPOXY)
#include <epoxy/gl.h>
#else
#include <GLES2/gl2.h>
#endif

#if USE(GBM)
#include <WebCore/DRMDeviceManager.h>
#include <WebCore/GBMVersioning.h>
#include <drm_fourcc.h>
#endif

#if USE(WPE_RENDERER)
#include <WebCore/PlatformDisplayLibWPE.h>
#include <wpe/wpe-egl.h>
#include <wtf/UniStdExtras.h>
#endif

#if OS(ANDROID)
#include <WebCore/BufferFormatAndroid.h>
#include <android/hardware_buffer.h>
#include <drm/drm_fourcc.h>
#include <wtf/android/RefPtrAndroid.h>
#endif

#if USE(GLIB_EVENT_LOOP)
#include <wtf/glib/RunLoopSourcePriority.h>
#endif

namespace WebKit {
using namespace WebCore;

namespace {
// Presents the rendered FBO on the app's Screen window with EGL: the child
// window surface is made current, the FBO color texture is blitted with a
// full-screen quad, then eglSwapBuffers + screen_post_window. The normal IPC
// frame flow is kept for compositor flow control.
struct QuadPresenter {
    screen_context_t screenContext { nullptr };
    screen_window_t window { nullptr };
    EGLSurface surface { EGL_NO_SURFACE };
    EGLContext context { EGL_NO_CONTEXT };
    EGLConfig config { nullptr };
    GLuint program { 0 };
    GLuint vertexBuffer { 0 };
    bool tried { false };
    bool ready { false };
};

QuadPresenter& quadPresenter()
{
    static QuadPresenter presenter;
    if (presenter.tried)
        return presenter;
    presenter.tried = true;
    const char* group = getenv("BB10_DIRECT_GROUP");
    if (!group || !*group)
        return presenter;
    const char* partValue = getenv("BB10_QUAD_PART");
    int part = partValue ? atoi(partValue) : 4;
    EGLDisplay display = eglGetCurrentDisplay();
    EGLContext context = eglGetCurrentContext();
    if (display == EGL_NO_DISPLAY || context == EGL_NO_CONTEXT)
        return presenter;
    EGLint configId = 0;
    if (!eglQueryContext(display, context, EGL_CONFIG_ID, &configId))
        return presenter;
    EGLint count = 0;
    eglGetConfigs(display, nullptr, 0, &count);
    Vector<EGLConfig> configs(count);
    eglGetConfigs(display, configs.mutableSpan().data(), count, &count);
    for (auto candidate : configs) {
        EGLint id = 0;
        if (eglGetConfigAttrib(display, candidate, EGL_CONFIG_ID, &id) && id == configId) {
            presenter.config = candidate;
            break;
        }
    }
    if (!presenter.config) {
        WTFLogAlways("BB10 quad: no EGLConfig found for context config id=%d", configId);
        return presenter;
    }
    {
        EGLint surfaceType = 0, renderable = 0, r = 0, g = 0, b = 0, a = 0;
        eglGetConfigAttrib(display, presenter.config, EGL_SURFACE_TYPE, &surfaceType);
        eglGetConfigAttrib(display, presenter.config, EGL_RENDERABLE_TYPE, &renderable);
        eglGetConfigAttrib(display, presenter.config, EGL_RED_SIZE, &r);
        eglGetConfigAttrib(display, presenter.config, EGL_GREEN_SIZE, &g);
        eglGetConfigAttrib(display, presenter.config, EGL_BLUE_SIZE, &b);
        eglGetConfigAttrib(display, presenter.config, EGL_ALPHA_SIZE, &a);
        WTFLogAlways("BB10 quad context config id=%d surfaceType=0x%x renderable=0x%x rgba=%d,%d,%d,%d", configId, surfaceType, renderable, r, g, b, a);
    }
    if (screen_create_context(&presenter.screenContext, SCREEN_APPLICATION_CONTEXT) != 0)
        return presenter;
    if (screen_create_window_type(&presenter.window, presenter.screenContext, SCREEN_CHILD_WINDOW) != 0)
        return presenter;
    if (screen_join_window_group(presenter.window, group) != 0)
        return presenter;
    int size[2] = { 720, 720 };
    int format = SCREEN_FORMAT_RGBA8888;
    int usage = SCREEN_USAGE_OPENGL_ES2 | SCREEN_USAGE_WRITE;
    int zorder = 6;
    int sensitivity = SCREEN_SENSITIVITY_NEVER;
    int visible = 1;
    screen_set_window_property_iv(presenter.window, SCREEN_PROPERTY_SIZE, size);
    screen_set_window_property_iv(presenter.window, SCREEN_PROPERTY_FORMAT, &format);
    screen_set_window_property_iv(presenter.window, SCREEN_PROPERTY_USAGE, &usage);
    screen_set_window_property_iv(presenter.window, SCREEN_PROPERTY_ZORDER, &zorder);
    screen_set_window_property_iv(presenter.window, SCREEN_PROPERTY_SENSITIVITY, &sensitivity);
    screen_create_window_buffers(presenter.window, 2);
    screen_set_window_property_iv(presenter.window, SCREEN_PROPERTY_VISIBLE, &visible);
    if (part <= 1) {
        WTFLogAlways("BB10 quad part=1 window=%p", presenter.window);
        return presenter;
    }
    presenter.surface = eglCreateWindowSurface(display, presenter.config, presenter.window, nullptr);
    if (presenter.surface == EGL_NO_SURFACE) {
        WTFLogAlways("BB10 quad: eglCreateWindowSurface failed 0x%x", eglGetError());
        return presenter;
    }
    if (part <= 2) {
        WTFLogAlways("BB10 quad part=2 window=%p surface=%p", presenter.window, presenter.surface);
        return presenter;
    }
    static const char* vertexSource =
        "attribute vec2 position; varying vec2 uv;"
        "void main() { uv = position * 0.5 + 0.5; gl_Position = vec4(position, 0.0, 1.0); }";
    static const char* fragmentSource =
        "precision mediump float; varying vec2 uv; uniform sampler2D frame;"
        "void main() { gl_FragColor = texture2D(frame, uv); }";
    auto compile = [](GLenum type, const char* source) -> GLuint {
        GLuint shader = glCreateShader(type);
        glShaderSource(shader, 1, &source, nullptr);
        glCompileShader(shader);
        return shader;
    };
    GLuint vertexShader = compile(GL_VERTEX_SHADER, vertexSource);
    GLuint fragmentShader = compile(GL_FRAGMENT_SHADER, fragmentSource);
    presenter.program = glCreateProgram();
    glAttachShader(presenter.program, vertexShader);
    glAttachShader(presenter.program, fragmentShader);
    glLinkProgram(presenter.program);
    if (part <= 3) {
        WTFLogAlways("BB10 quad part=3 window=%p surface=%p program=%u", presenter.window, presenter.surface, presenter.program);
        return presenter;
    }
    presenter.ready = true;
    WTFLogAlways("BB10 quad part=4 ready window=%p surface=%p", presenter.window, presenter.surface);
    return presenter;
}

void presentQuad(GLuint texture)
{
    const char* stageValue = getenv("BB10_QUAD_STAGE");
    int stageLimit = stageValue ? atoi(stageValue) : 5;
    if (stageLimit <= 0)
        return;
    auto& presenter = quadPresenter();
    if (!presenter.ready || !texture)
        return;
    EGLDisplay display = eglGetCurrentDisplay();
    EGLContext previousContext = eglGetCurrentContext();
    EGLSurface previousDraw = eglGetCurrentSurface(EGL_DRAW);
    EGLSurface previousRead = eglGetCurrentSurface(EGL_READ);
    if (stageLimit <= 1) {
        WTFLogAlways("BB10 quad stage=1 created window=%p surface=%p glErr=0x%x eglErr=0x%x", presenter.window, presenter.surface, glGetError(), eglGetError());
        return;
    }
    if (!eglMakeCurrent(display, presenter.surface, presenter.surface, previousContext)) {
        WTFLogAlways("BB10 quad stage=%d makeCurrent failed eglErr=0x%x", stageLimit, eglGetError());
        return;
    }
    WTFLogAlways("BB10 quad stage=%d makeCurrent ok glErr=0x%x", stageLimit, glGetError());
    auto restore = [&]() {
        if (!eglMakeCurrent(display, previousDraw, previousRead, previousContext))
            WTFLogAlways("BB10 quad stage=%d restore failed eglErr=0x%x", stageLimit, eglGetError());
        else
            WTFLogAlways("BB10 quad stage=%d restore ok eglErr=0x%x", stageLimit, eglGetError());
    };
    if (stageLimit <= 2) {
        restore();
        return;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, 720, 720);
    const char* solidValue = getenv("BB10_QUAD_SOLID");
    bool solid = solidValue && *solidValue && strcmp(solidValue, "0") != 0;
    if (solid) {
        glClearColor(1, 0, 1, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        WTFLogAlways("BB10 quad stage=%d solid magenta", stageLimit);
    } else {
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        glUseProgram(presenter.program);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, texture);
        glUniform1i(glGetUniformLocation(presenter.program, "frame"), 0);
        GLint position = glGetAttribLocation(presenter.program, "position");
        static const float vertices[] = { -1, -1, 1, -1, -1, 1, 1, 1 };
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glEnableVertexAttribArray(position);
        glVertexAttribPointer(position, 2, GL_FLOAT, GL_FALSE, 0, vertices);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    WTFLogAlways("BB10 quad stage=%d draw ok glErr=0x%x", stageLimit, glGetError());
    if (stageLimit <= 3) {
        restore();
        return;
    }
    EGLBoolean swapped = eglSwapBuffers(display, presenter.surface);
    WTFLogAlways("BB10 quad stage=%d swap=%d eglErr=0x%x glErr=0x%x", stageLimit, (int)swapped, eglGetError(), glGetError());
    if (stageLimit <= 4) {
        restore();
        return;
    }
    screen_buffer_t buffers[2] = { nullptr, nullptr };
    int postRc = -1;
    errno = 0;
    int getRc = screen_get_window_property_pv(presenter.window, SCREEN_PROPERTY_RENDER_BUFFERS, (void**)buffers);
    int getErrno = errno;
    if (getRc == 0 && buffers[0]) {
        int dirty[4] = { 0, 0, 720, 720 };
        errno = 0;
        postRc = screen_post_window(presenter.window, buffers[0], 1, dirty, 0);
        int postErrno = errno;
        WTFLogAlways("BB10 quad stage=%d post rc=%d errno=%d (%s) buffers=%p,%p glErr=0x%x eglErr=0x%x", stageLimit, postRc, postErrno, strerror(postErrno), buffers[0], buffers[1], glGetError(), eglGetError());
    } else {
        postRc = -2;
        WTFLogAlways("BB10 quad stage=%d getRenderBuffers rc=%d errno=%d (%s) buffers=%p,%p", stageLimit, getRc, getErrno, strerror(getErrno), buffers[0], buffers[1]);
    }
    restore();
}
}

namespace {
// Zero-copy path: Skia renders into the Screen window buffer itself.
// EGL_KHR_image_pixmap lets a Screen buffer become an EGLImage, which is
// bound as the framebuffer's color renderbuffer; the normal WPE buffer flow
// keeps the compositor running while screen_post_window presents the frame.
struct ZeroCopyWindow {
    screen_context_t context { nullptr };
    screen_window_t window { nullptr };
    screen_buffer_t buffer { nullptr };
    bool tried { false };
};

ZeroCopyWindow& zeroCopyWindow()
{
    static ZeroCopyWindow zero;
    if (zero.tried)
        return zero;
    zero.tried = true;
    const char* group = getenv("BB10_DIRECT_GROUP");
    if (!group || !*group)
        return zero;
    if (screen_create_context(&zero.context, SCREEN_APPLICATION_CONTEXT) != 0)
        return zero;
    if (screen_create_window_type(&zero.window, zero.context, SCREEN_CHILD_WINDOW) != 0)
        return zero;
    if (screen_join_window_group(zero.window, group) != 0)
        return zero;
    int size[2] = { 720, 720 };
    int format = SCREEN_FORMAT_RGBA8888;
    int usage = SCREEN_USAGE_OPENGL_ES2 | SCREEN_USAGE_WRITE;
    int position[2] = { 0, 0 };
    int zorder = 4;
    int sensitivity = SCREEN_SENSITIVITY_NEVER;
    int visible = 1;
    screen_set_window_property_iv(zero.window, SCREEN_PROPERTY_SIZE, size);
    screen_set_window_property_iv(zero.window, SCREEN_PROPERTY_FORMAT, &format);
    screen_set_window_property_iv(zero.window, SCREEN_PROPERTY_USAGE, &usage);
    screen_set_window_property_iv(zero.window, SCREEN_PROPERTY_POSITION, position);
    screen_set_window_property_iv(zero.window, SCREEN_PROPERTY_ZORDER, &zorder);
    screen_set_window_property_iv(zero.window, SCREEN_PROPERTY_SENSITIVITY, &sensitivity);
    screen_create_window_buffers(zero.window, 1);
    screen_get_window_property_pv(zero.window, SCREEN_PROPERTY_RENDER_BUFFERS, (void**)&zero.buffer);
    screen_set_window_property_iv(zero.window, SCREEN_PROPERTY_VISIBLE, &visible);
    WTFLogAlways("BB10 zero-copy: window in '%s' buffer=%p", group, zero.buffer);
    return zero;
}

EGLImage createPixmapImage(screen_buffer_t buffer)
{
    typedef EGLImage (*CreateImageFn)(EGLDisplay, EGLContext, EGLenum, EGLClientBuffer, const EGLint*);
    auto createImage = (CreateImageFn)eglGetProcAddress("eglCreateImageKHR");
    if (!createImage || !buffer)
        return EGL_NO_IMAGE;
    EGLDisplay display = eglGetCurrentDisplay();
    if (display == EGL_NO_DISPLAY) {
        WTFLogAlways("BB10 zero-copy: no current EGL display");
        return EGL_NO_IMAGE;
    }
    EGLContext context = eglGetCurrentContext();
    EGLint attributes[] = { EGL_NONE };
    EGLImage image = createImage(display, context, EGL_NATIVE_PIXMAP_KHR, (EGLClientBuffer)buffer, attributes);
    EGLint error = eglGetError();
    WTFLogAlways("BB10 zero-copy: eglCreateImageKHR image=%p err=0x%x display=%p ctx=%p buffer=%p",
        image, error, display, context, buffer);
    return image;
}
}

namespace {
// A crash abort()s before stdio flushes; keep stderr unbuffered and dump the
// pc plus raw stack words from the fatal signal so the aborting chain can be
// resolved offline against the library symbols.
#include <dlfcn.h>
#include <signal.h>
#include <ucontext.h>

static void bb10FatalSignalHandler(int signo, siginfo_t* info, void* context)
{
    UNUSED_PARAM(info);
    auto* uc = static_cast<ucontext_t*>(context);
    unsigned pc = (unsigned)ARM_GET_REGIP(&uc->uc_mcontext.cpu);
    unsigned sp = (unsigned)ARM_GET_REGSP(&uc->uc_mcontext.cpu);
    unsigned lr = (unsigned)uc->uc_mcontext.cpu.gpr[ARM_REG_LR];
    fprintf(stderr, "BB10 fatal signal %d pc=%08x sp=%08x lr=%08x\n", signo, pc, sp, lr);
    Dl_info dlInfo;
    if (dladdr((void*)(uintptr_t)pc, &dlInfo) && dlInfo.dli_fname) {
        unsigned base = (unsigned)(uintptr_t)dlInfo.dli_fbase;
        fprintf(stderr, "BB10 fatal pc sym=%s base=%08x off=%08x\n", dlInfo.dli_fname, base, pc - base);
        if (dlInfo.dli_sname && dlInfo.dli_saddr)
            fprintf(stderr, "BB10 fatal pc symbol=%s+0x%x\n", dlInfo.dli_sname, pc - (unsigned)(uintptr_t)dlInfo.dli_saddr);
    } else
        fprintf(stderr, "BB10 fatal pc symbol lookup failed\n");
    if (dladdr((void*)(uintptr_t)lr, &dlInfo) && dlInfo.dli_fname) {
        unsigned base = (unsigned)(uintptr_t)dlInfo.dli_fbase;
        fprintf(stderr, "BB10 fatal lr sym=%s base=%08x off=%08x\n", dlInfo.dli_fname, base, lr - base);
        if (dlInfo.dli_sname && dlInfo.dli_saddr)
            fprintf(stderr, "BB10 fatal lr symbol=%s+0x%x\n", dlInfo.dli_sname, lr - (unsigned)(uintptr_t)dlInfo.dli_saddr);
    } else
        fprintf(stderr, "BB10 fatal lr symbol lookup failed\n");
    const unsigned* stack = (const unsigned*)sp;
    for (int i = 0; i < 256; ++i) {
        fprintf(stderr, "BB10 stk %02d: %08x\n", i, stack[i]);
        Dl_info si;
        if (dladdr((void*)(uintptr_t)stack[i], &si) && si.dli_fname) {
            unsigned base = (unsigned)(uintptr_t)si.dli_fbase;
            fprintf(stderr, "BB10 stkdl %02d: %s+0x%x", i, si.dli_fname, stack[i] - base);
            if (si.dli_sname)
                fprintf(stderr, " sym=%s", si.dli_sname);
            fprintf(stderr, "\n");
        }
    }
    fprintf(stderr, "BB10 fatal aborting via raise\n");
    signal(signo, SIG_DFL);
    raise(signo);
}

__attribute__((constructor)) static void bb10UnbufferStderr()
{
    setvbuf(stderr, nullptr, _IONBF, 0);
    struct sigaction action;
    memset(&action, 0, sizeof action);
    action.sa_sigaction = bb10FatalSignalHandler;
    action.sa_flags = SA_SIGINFO;
    sigaction(SIGABRT, &action, nullptr);
    sigaction(SIGSEGV, &action, nullptr);
    sigaction(SIGBUS, &action, nullptr);
    sigaction(SIGILL, &action, nullptr);
    sigaction(SIGTRAP, &action, nullptr);
    sigaction(SIGFPE, &action, nullptr);
    sigaction(SIGSYS, &action, nullptr);
    sigaction(SIGTERM, &action, nullptr);
    sigaction(SIGHUP, &action, nullptr);
}
}

static bool bb10QuadEnabled()
{
    const char* value = getenv("BB10_PRESENT_QUAD");
    return value && *value && strcmp(value, "0") != 0;
}

WTF_MAKE_TZONE_ALLOCATED_IMPL(AcceleratedSurface);

Ref<AcceleratedSurface> AcceleratedSurface::create(WebPage& webPage, Function<void()>&& frameCompleteHandler, RenderingPurpose renderingPurpose, bool useSkia)
{
    return adoptRef(*new AcceleratedSurface(webPage, WTF::move(frameCompleteHandler), renderingPurpose, useSkia));
}

static uint64_t generateID()
{
    static uint64_t identifier = 0;
    return ++identifier;
}

static bool useExplicitSync()
{
    auto& display = PlatformDisplay::sharedDisplay();
    auto& extensions = display.eglExtensions();
    return extensions.ANDROID_native_fence_sync && (display.eglCheckVersion(1, 5) || extensions.KHR_fence_sync);
}

AcceleratedSurface::AcceleratedSurface(WebPage& webPage, Function<void()>&& frameCompleteHandler, RenderingPurpose renderingPurpose, bool useSkia)
    : m_webPage(webPage)
    , m_frameCompleteHandler(WTF::move(frameCompleteHandler))
    , m_useSkia(useSkia)
    , m_id(generateID())
    , m_renderingPurpose(renderingPurpose)
#if PLATFORM(GTK) || ENABLE(WPE_PLATFORM)
    , m_hardwareAccelerationEnabled(webPage.corePage()->settings().hardwareAccelerationEnabled()
#if OS(QNX)
        // No shared EGL display on BB10: force the CPU/SHM path even though the
        // WPE settings still advertise hardware acceleration.
        && PlatformDisplay::sharedDisplayIfExists()
#endif
    )
#endif
    , m_backgroundColor(webPage.backgroundColor())
    , m_swapChain(*this)
    , m_isVisible(webPage.activityState().contains(ActivityState::IsVisible))
    , m_useExplicitSync(usesGL() && useExplicitSync())
#if ENABLE(DAMAGE_TRACKING)
    , m_damageTracker(m_swapChain, !usesGL())
#endif
{
    WTFLogAlways("BB10 surface: constructor body reached, type=%d", (int)m_swapChain.type());
}

AcceleratedSurface::~AcceleratedSurface() = default;

WTF_MAKE_TZONE_ALLOCATED_IMPL(AcceleratedSurface::RenderTarget);

AcceleratedSurface::RenderTarget::RenderTarget(AcceleratedSurface& surface, const IntSize& size)
    : m_id(RendererBufferIdentifier::generate())
    , m_surface(surface)
    , m_size(size)
{
}

AcceleratedSurface::RenderTarget::~RenderTarget() = default;

void AcceleratedSurface::RenderTarget::createSkiaSurfaceForFramebuffer(unsigned fbo)
{
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        LOG_ERROR("AcceleratedSurface was unable to construct a complete framebuffer for the Skia render target");
        return;
    }

    GLint stencilBits;
    glGetIntegerv(GL_STENCIL_BITS, &stencilBits);

    auto& display = PlatformDisplay::sharedDisplay();
    GLContext::ScopedGLContextCurrent scopedCurrent(*display.skiaGLContext());

    GrGLFramebufferInfo framebufferInfo;
    framebufferInfo.fFBOID = fbo;
    framebufferInfo.fFormat = GL_RGBA8;
    auto backendRenderTarget = GrBackendRenderTargets::MakeGL(m_size.width(), m_size.height(), 0, stencilBits, framebufferInfo);
    auto origin = m_surface->shouldPaintMirrored() ? kBottomLeft_GrSurfaceOrigin : kTopLeft_GrSurfaceOrigin;
#if USE(WPE_RENDERER)
    if (m_surface->isLegacyWPERenderer() && !m_surface->window())
        origin = kTopLeft_GrSurfaceOrigin;
#endif
    auto properties = FontRenderOptions::singleton().createSurfaceProps();
    m_skiaSurface = SkSurfaces::WrapBackendRenderTarget(display.skiaGrContext(), backendRenderTarget, origin, kRGBA_8888_SkColorType, SkColorSpace::MakeSRGB(), &properties);
}

#if PLATFORM(GTK) || ENABLE(WPE_PLATFORM)
WTF_MAKE_TZONE_ALLOCATED_IMPL(AcceleratedSurface::RenderTargetShareableBuffer);

AcceleratedSurface::RenderTargetShareableBuffer::RenderTargetShareableBuffer(AcceleratedSurface& surface, const IntSize& size)
    : RenderTarget(surface, size)
{
    if (!m_surface->usesGL())
        return;

    glGenFramebuffers(1, &m_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, m_fbo);

    glGenRenderbuffers(1, &m_depthStencilBuffer);
    glBindRenderbuffer(GL_RENDERBUFFER, m_depthStencilBuffer);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8_OES, size.width(), size.height());

    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, m_depthStencilBuffer);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, m_depthStencilBuffer);
}

AcceleratedSurface::RenderTargetShareableBuffer::~RenderTargetShareableBuffer()
{
    m_skiaSurface = nullptr;

    if (m_fbo)
        glDeleteFramebuffers(1, &m_fbo);

    if (m_depthStencilBuffer)
        glDeleteRenderbuffers(1, &m_depthStencilBuffer);

    if (m_colorBuffer)
        glDeleteRenderbuffers(1, &m_colorBuffer);

    WebProcess::singleton().parentProcessConnection()->send(Messages::AcceleratedBackingStore::DidDestroyBuffer(m_id), m_surface->surfaceID());
}

void AcceleratedSurface::RenderTargetShareableBuffer::initializeColorBuffer(EGLImage image)
{
    if (bb10QuadEnabled()) {
        // Texture color attachment: it is blitted to the Screen window.
        glGenTextures(1, &m_colorTexture);
        glBindTexture(GL_TEXTURE_2D, m_colorTexture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, m_size.width(), m_size.height(), 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_colorTexture, 0);
        if (m_surface->useSkia())
            createSkiaSurfaceForFramebuffer(m_fbo);
        return;
    }
    glGenRenderbuffers(1, &m_colorBuffer);
    glBindRenderbuffer(GL_RENDERBUFFER, m_colorBuffer);
    if (image)
        glEGLImageTargetRenderbufferStorageOES(GL_RENDERBUFFER, image);
    else
        glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, m_size.width(), m_size.height());
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, m_colorBuffer);

    if (m_surface->useSkia())
        createSkiaSurfaceForFramebuffer(m_fbo);
}

void AcceleratedSurface::RenderTargetShareableBuffer::sendFrame(Vector<WebCore::IntRect, 1>&& damageRects)
{
    if (bb10QuadEnabled())
        presentQuad(m_colorTexture);
    WebProcess::singleton().parentProcessConnection()->send(Messages::AcceleratedBackingStore::Frame(m_id, WTF::move(damageRects), WTF::move(m_renderingFenceFD)), m_surface->surfaceID());
}

void AcceleratedSurface::RenderTargetShareableBuffer::willRenderFrame()
{
    if (m_releaseFenceFD) {
        if (auto fence = GLFence::importFD(PlatformDisplay::sharedDisplay().glDisplay(), WTF::move(m_releaseFenceFD)))
            fence->serverWait();
    }

    if (!m_surface->useSkia()) {
        glBindFramebuffer(GL_FRAMEBUFFER, m_fbo);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
            LOG_ERROR("AcceleratedSurface was unable to construct a complete framebuffer");
    }
}

std::unique_ptr<GLFence> AcceleratedSurface::RenderTargetShareableBuffer::createRenderingFence(bool useExplicitSync) const
{
    auto& display = PlatformDisplay::sharedDisplay().glDisplay();
    if (useExplicitSync && supportsExplicitSync()) {
        if (auto fence = GLFence::createExportable(display))
            return fence;
    }
    return GLFence::create(display);
}

void AcceleratedSurface::RenderTargetShareableBuffer::sync(bool useExplicitSync)
{
    if (auto fence = createRenderingFence(useExplicitSync)) {
        m_renderingFenceFD = fence->exportFD();
        if (!m_renderingFenceFD)
            fence->clientWait();
    } else if (!m_surface->useSkia())
        glFlush();
}

void AcceleratedSurface::RenderTargetShareableBuffer::setReleaseFenceFD(UnixFileDescriptor&& releaseFence)
{
    m_releaseFenceFD = WTF::move(releaseFence);
}

#if USE(GBM)
std::unique_ptr<AcceleratedSurface::RenderTarget> AcceleratedSurface::RenderTargetEGLImage::create(AcceleratedSurface& surface, const IntSize& size, const BufferFormat& bufferFormat)
{
    if (!bufferFormat.fourcc) {
        WTFLogAlways("Failed to create GBM buffer of size %dx%d: no valid format found", size.width(), size.height());
        return nullptr;
    }

    auto gbmDevice = bufferFormat.gbmDevice;
    if (!gbmDevice) {
        gbmDevice = DRMDeviceManager::singleton().mainGBMDevice(bufferFormat.usage == RendererBufferFormat::Usage::Scanout ?
            DRMDeviceManager::NodeType::Primary : DRMDeviceManager::NodeType::Render);
    }
    if (!gbmDevice) {
        WTFLogAlways("Failed to create GBM buffer of size %dx%d: no GBM device found", size.width(), size.height());
        return nullptr;
    }

    struct gbm_bo* bo = nullptr;
    uint32_t flags = bufferFormat.usage == RendererBufferFormat::Usage::Scanout ? GBM_BO_USE_SCANOUT : GBM_BO_USE_RENDERING;
    auto enableModifiers = bufferFormat.modifiers.size() == 1 && bufferFormat.modifiers[0] == DRM_FORMAT_MOD_INVALID
        ? DMABufBufferAttributes::EnableModifiers::No : DMABufBufferAttributes::EnableModifiers::Yes;
    if (enableModifiers == DMABufBufferAttributes::EnableModifiers::Yes && !bufferFormat.modifiers.isEmpty())
        bo = gbm_bo_create_with_modifiers2(gbmDevice->device(), size.width(), size.height(), bufferFormat.fourcc, bufferFormat.modifiers.span().data(), bufferFormat.modifiers.size(), flags);

    if (!bo) {
        if (bufferFormat.usage == RendererBufferFormat::Usage::Mapping)
            flags |= GBM_BO_USE_LINEAR;
        bo = gbm_bo_create(gbmDevice->device(), size.width(), size.height(), bufferFormat.fourcc, flags);
    }

    if (!bo) {
        WTFLogAlways("Failed to create GBM buffer of size %dx%d: %s", size.width(), size.height(), safeStrerror(errno).data());
        return nullptr;
    }

    auto dmaBufAttributes = DMABufBufferAttributes::fromGBMBufferObject(bo, enableModifiers);
    if (!dmaBufAttributes) {
        gbm_bo_destroy(bo);
        WTFLogAlways("Failed to extract DMA-buf attributes from GBM buffer of size %dx%d", size.width(), size.height()); // NOLINT
        return nullptr;
    }

    auto& display = PlatformDisplay::sharedDisplay();
    auto image = DMABufBuffer::createEGLImage(display.glDisplay(), *dmaBufAttributes);
    gbm_bo_destroy(bo);
    if (!image) {
        WTFLogAlways("Failed to create EGL image for DMABufs with size %dx%d", size.width(), size.height());
        return nullptr;
    }

    return makeUnique<RenderTargetEGLImage>(surface, size, image, WTF::move(*dmaBufAttributes), bufferFormat.usage);
}

AcceleratedSurface::RenderTargetEGLImage::RenderTargetEGLImage(AcceleratedSurface& surface, const IntSize& size, EGLImage image, DMABufBufferAttributes&& dmaBufAttributes, RendererBufferFormat::Usage usage)
    : RenderTargetShareableBuffer(surface, size)
    , m_image(image)
{
    initializeColorBuffer(m_image);
    WebProcess::singleton().parentProcessConnection()->send(Messages::AcceleratedBackingStore::DidCreateDMABufBuffer(m_id, WTF::move(dmaBufAttributes), usage), m_surface->surfaceID());
}
#endif // USE(GBM)

#if OS(ANDROID)
static uint64_t usageToAHardwareBufferUsage(RendererBufferFormat::Usage usage)
{
    switch (usage) {
    case RendererBufferFormat::Usage::Rendering:
        return AHARDWAREBUFFER_USAGE_GPU_FRAMEBUFFER | AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE;
    case RendererBufferFormat::Usage::Mapping:
        return AHARDWAREBUFFER_USAGE_GPU_FRAMEBUFFER | AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE | AHARDWAREBUFFER_USAGE_CPU_READ_RARELY;
    case RendererBufferFormat::Usage::Scanout:
        // FIXME(297316): Add the AHARDWAREBUFFER_USAGE_CPU_READ_RARELY flag to allow using AHardwareBuffer_lock()
        return AHARDWAREBUFFER_USAGE_GPU_FRAMEBUFFER | AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE | AHARDWAREBUFFER_USAGE_FRONT_BUFFER | AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY;
    }
}

std::unique_ptr<AcceleratedSurface::RenderTarget> AcceleratedSurface::RenderTargetEGLImage::create(AcceleratedSurface& surface, const WebCore::IntSize& size, const BufferFormat& bufferFormat)
{
    const auto hardwareBufferFormat = toAHardwareBufferFormat(bufferFormat.fourcc);
    if (!hardwareBufferFormat) {
        LOG_ERROR("Failed to create AHardwareBuffer of size %dx%d: no valid format found (FourCC=%s)",
            size.width(), size.height(), FourCC(bufferFormat.fourcc).string().data());
        return nullptr;
    }

    AHardwareBuffer_Desc description = { };
    description.width = size.width();
    description.height = size.height();
    description.layers = 1;
    description.format = hardwareBufferFormat.value();
    description.usage = usageToAHardwareBufferUsage(bufferFormat.usage);

    AHardwareBuffer* hardwareBufferPtr { nullptr };
    int result = AHardwareBuffer_allocate(&description, &hardwareBufferPtr);
    if (result) {
        LOG_ERROR("Failed to create AHardwareBuffer of size %dx%d, format %s, error code: %d",
            size.width(), size.height(), FourCC(bufferFormat.fourcc).string().data(), result);
        return nullptr;
    }
    auto hardwareBuffer = adoptRef(hardwareBufferPtr);

    const Vector<EGLAttrib> attributes { EGL_IMAGE_PRESERVED, EGL_TRUE, EGL_NONE };

    auto& display = WebCore::PlatformDisplay::sharedDisplay();
    auto clientBuffer = eglGetNativeClientBufferANDROID(hardwareBuffer.get());
    if (!clientBuffer) {
        LOG_ERROR("Failed to create client buffer for AHarwareBuffer of size %dx%d, format %s. EGL error: %#04x",
            size.width(), size.height(), FourCC(bufferFormat.fourcc).string().data(), eglGetError());
        return nullptr;
    }

    auto image = display.createEGLImage(EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID, clientBuffer, attributes);
    if (image == EGL_NO_IMAGE) {
        LOG_ERROR("Failed to bind AHardwareBuffer to an EGLImage. This is typically caused by "
            "a version mismatch between the gralloc implementation and the OpenGL/EGL driver. "
            "Please contact your GPU vendor to resolve this problem. EGL error: %#04x", eglGetError());
        return nullptr;
    }

    return makeUnique<RenderTargetEGLImage>(surface, size, image, WTF::move(hardwareBuffer));
}

AcceleratedSurface::RenderTargetEGLImage::RenderTargetEGLImage(AcceleratedSurface& surface, const WebCore::IntSize& size, EGLImage image, RefPtr<AHardwareBuffer>&& hardwareBuffer)
    : RenderTargetShareableBuffer(surface, size)
    , m_image(image)
{
    initializeColorBuffer(m_image);
    WebProcess::singleton().parentProcessConnection()->send(Messages::AcceleratedBackingStore::DidCreateAndroidBuffer(m_id, WTF::move(hardwareBuffer)), m_surface->surfaceID());
}
#endif // OS(ANDROID)

#if USE(GBM) || OS(ANDROID)
AcceleratedSurface::RenderTargetEGLImage::~RenderTargetEGLImage()
{
    if (m_image)
        PlatformDisplay::sharedDisplay().destroyEGLImage(m_image);
}
#endif // USE(GBM) || OS(ANDROID)

std::unique_ptr<AcceleratedSurface::RenderTarget> AcceleratedSurface::RenderTargetSHMImage::create(AcceleratedSurface& surface, const IntSize& size)
{
    RefPtr buffer = ShareableBitmap::create({ size });
    if (!buffer) {
        WTFLogAlways("Failed to allocate shared memory buffer of size %dx%d", size.width(), size.height());
        return nullptr;
    }

    auto bufferHandle = buffer->createReadOnlyHandle();
    if (!bufferHandle) {
        WTFLogAlways("Failed to create handle for shared memory buffer");
        return nullptr;
    }

    return makeUnique<RenderTargetSHMImage>(surface, size, Ref { *buffer }, WTF::move(*bufferHandle));
}

AcceleratedSurface::RenderTargetSHMImage::RenderTargetSHMImage(AcceleratedSurface& surface, const IntSize& size, Ref<ShareableBitmap>&& bitmap, ShareableBitmap::Handle&& bitmapHandle)
    : RenderTargetShareableBuffer(surface, size)
    , m_bitmap(WTF::move(bitmap))
{
    if (m_surface->usesGL()) {
        EGLImage image = EGL_NO_IMAGE;
        if (getenv("BB10_DIRECT_GROUP"))
            image = createPixmapImage(zeroCopyWindow().buffer);
        initializeColorBuffer(image);
    }
    else if (m_surface->useSkia())
        m_skiaSurface = m_bitmap->createSurface();

    WebProcess::singleton().parentProcessConnection()->send(Messages::AcceleratedBackingStore::DidCreateSHMBuffer(m_id, WTF::move(bitmapHandle)), m_surface->surfaceID());
}

AcceleratedSurface::RenderTargetSHMImage::~RenderTargetSHMImage() = default;

void AcceleratedSurface::RenderTargetSHMImage::didRenderFrame()
{
    // Zero-copy mode: the Screen window carries the pixels, so no readback.
    if (getenv("BB10_NO_READBACK") || bb10QuadEnabled())
        return;
    if (m_fbo) {
        // GPU-rendered frame: the pixels live in the framebuffer, not in the
        // Skia surface. The Adreno driver does not support BGRA readback, so
        // read RGBA and swizzle into the BGRA bitmap.
        GLContext::ScopedGLContextCurrent scopedCurrent(*PlatformDisplay::sharedDisplay().skiaGLContext());
        glBindFramebuffer(GL_FRAMEBUFFER, m_fbo);
        int width = m_bitmap->size().width();
        int height = m_bitmap->size().height();
        static Vector<unsigned char> rgba;
        size_t needed = (size_t)width * (size_t)height * 4;
        if (rgba.size() < needed)
            rgba.grow(needed);
        glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, rgba.mutableSpan().data());
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        unsigned char* dst = m_bitmap->mutableSpan().data();
        int dstStride = m_bitmap->bytesPerRow();
        for (int y = 0; y < height; ++y) {
            const unsigned char* srcRow = rgba.span().data() + (size_t)y * (size_t)width * 4;
            unsigned char* dstRow = dst + (size_t)y * (size_t)dstStride;
            for (int x = 0; x < width; ++x) {
                dstRow[x * 4 + 0] = srcRow[x * 4 + 2];
                dstRow[x * 4 + 1] = srcRow[x * 4 + 1];
                dstRow[x * 4 + 2] = srcRow[x * 4 + 0];
                dstRow[x * 4 + 3] = srcRow[x * 4 + 3];
            }
        }
    } else if (m_surface->useSkia()) {
        if (!m_skiaSurface)
            return;

        SkImageInfo info = SkImageInfo::Make(m_bitmap->size().width(), m_bitmap->size().height(), SkColorType::kBGRA_8888_SkColorType, SkAlphaType::kPremul_SkAlphaType);
        m_skiaSurface->readPixels(info, m_bitmap->mutableSpan().data(), m_bitmap->bytesPerRow(), 0, 0);
    } else
        glReadPixels(0, 0, m_bitmap->size().width(), m_bitmap->size().height(), GL_BGRA, GL_UNSIGNED_BYTE, m_bitmap->mutableSpan().data());

    {
        static int dumps = 0;
        if (dumps < 2) {
            ++dumps;
            char path[64];
            snprintf(path, sizeof path, "/tmp/cpu-bitmap-%d.ppm", dumps);
            FILE* f = fopen(path, "w");
            if (f) {
                fprintf(f, "P6\n%d %d\n255\n", m_bitmap->size().width(), m_bitmap->size().height());
                for (int y = 0; y < m_bitmap->size().height(); ++y) {
                    const unsigned char* row = m_bitmap->mutableSpan().data() + (size_t)y * (size_t)m_bitmap->bytesPerRow();
                    for (int x = 0; x < m_bitmap->size().width(); ++x)
                        fwrite(row + x * 4, 1, 3, f);
                }
                fclose(f);
            }
            WTFLogAlways("BB10 cpu bitmap dump %d written (fbo=%d)", dumps, m_fbo);
        }
    }
}

void AcceleratedSurface::RenderTargetSHMImage::sendFrame(Vector<WebCore::IntRect, 1>&& damageRects)
{
    if (bb10QuadEnabled()) {
        static int skipped = 0;
        if (++skipped <= 3)
            WTFLogAlways("BB10 quad: sendFrame skipping glReadPixels (frame %d)", skipped);
        GLContext::ScopedGLContextCurrent scopedCurrent(*PlatformDisplay::sharedDisplay().skiaGLContext());
        RenderTargetShareableBuffer::sendFrame(WTF::move(damageRects));
        return;
    }
    if (m_fbo) {
        // Read the finished frame at the last moment; at didRenderFrame time
        // the framebuffer has not been drawn yet. The Adreno driver does not
        // support BGRA readback, so read RGBA and swizzle into the BGRA bitmap.
        GLContext::ScopedGLContextCurrent scopedCurrent(*PlatformDisplay::sharedDisplay().skiaGLContext());
        glBindFramebuffer(GL_FRAMEBUFFER, m_fbo);
        int width = m_bitmap->size().width();
        int height = m_bitmap->size().height();
        static Vector<unsigned char> rgba;
        size_t needed = (size_t)width * (size_t)height * 4;
        if (rgba.size() < needed)
            rgba.grow(needed);
        glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, rgba.mutableSpan().data());
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        unsigned char* dst = m_bitmap->mutableSpan().data();
        int dstStride = m_bitmap->bytesPerRow();
        for (int y = 0; y < height; ++y) {
            const unsigned char* srcRow = rgba.span().data() + (size_t)y * (size_t)width * 4;
            unsigned char* dstRow = dst + (size_t)y * (size_t)dstStride;
            for (int x = 0; x < width; ++x) {
                dstRow[x * 4 + 0] = srcRow[x * 4 + 2];
                dstRow[x * 4 + 1] = srcRow[x * 4 + 1];
                dstRow[x * 4 + 2] = srcRow[x * 4 + 0];
                dstRow[x * 4 + 3] = srcRow[x * 4 + 3];
            }
        }
        static int dumps = 0;
        if (dumps < 2) {
            ++dumps;
            char path[64];
            snprintf(path, sizeof path, "/tmp/send-bitmap-%d.ppm", dumps);
            FILE* f = fopen(path, "w");
            if (f) {
                fprintf(f, "P6\n%d %d\n255\n", width, height);
                for (int y = 0; y < height; ++y) {
                    const unsigned char* row = dst + (size_t)y * (size_t)dstStride;
                    for (int x = 0; x < width; ++x)
                        fwrite(row + x * 4, 1, 3, f);
                }
                fclose(f);
            }
            WTFLogAlways("BB10 send bitmap dump %d written", dumps);
        }
    }
    RenderTargetShareableBuffer::sendFrame(WTF::move(damageRects));
}

std::unique_ptr<AcceleratedSurface::RenderTarget> AcceleratedSurface::RenderTargetTexture::create(AcceleratedSurface& surface, const IntSize& size)
{
    auto texture = BitmapTexture::create(size);

    auto& display = PlatformDisplay::sharedDisplay();
    auto image = display.createEGLImage(eglGetCurrentContext(), EGL_GL_TEXTURE_2D, (EGLClientBuffer)(uint64_t)texture->id(), { });
    if (!image) {
        WTFLogAlways("Failed to create EGL image for texture");
        return nullptr;
    }

    int fourcc, planeCount;
    uint64_t modifier;
    if (!eglExportDMABUFImageQueryMESA(display.eglDisplay(), image, &fourcc, &planeCount, &modifier)) {
        WTFLogAlways("eglExportDMABUFImageQueryMESA failed");
        display.destroyEGLImage(image);
        return nullptr;
    }

    Vector<int> fdsOut(planeCount);
    Vector<int> stridesOut(planeCount);
    Vector<int> offsetsOut(planeCount);
    if (!eglExportDMABUFImageMESA(display.eglDisplay(), image, fdsOut.mutableSpan().data(), stridesOut.mutableSpan().data(), offsetsOut.mutableSpan().data())) {
        WTFLogAlways("eglExportDMABUFImageMESA failed");
        display.destroyEGLImage(image);
        return nullptr;
    }

    display.destroyEGLImage(image);

    Vector<UnixFileDescriptor> fds = fdsOut.map([](int fd) {
        return UnixFileDescriptor(fd, UnixFileDescriptor::Adopt);
    });
    Vector<uint32_t> strides = stridesOut.map([](int stride) {
        return static_cast<uint32_t>(stride);
    });
    Vector<uint32_t> offsets = offsetsOut.map([](int offset) {
        return static_cast<uint32_t>(offset);
    });

    return makeUnique<RenderTargetTexture>(surface, size, WTF::move(texture), fourcc, WTF::move(fds), WTF::move(offsets), WTF::move(strides), modifier);
}

AcceleratedSurface::RenderTargetTexture::RenderTargetTexture(AcceleratedSurface& surface, const IntSize& size, Ref<BitmapTexture>&& texture, uint32_t format, Vector<UnixFileDescriptor>&& fds, Vector<uint32_t>&& offsets, Vector<uint32_t>&& strides, uint64_t modifier)
    : RenderTargetShareableBuffer(surface, size)
    , m_texture(WTF::move(texture))
{
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_texture->id(), 0);
    if (m_surface->useSkia())
        createSkiaSurfaceForFramebuffer(m_fbo);

    WebProcess::singleton().parentProcessConnection()->send(Messages::AcceleratedBackingStore::DidCreateDMABufBuffer(m_id, { size, format, WTF::move(fds), WTF::move(offsets), WTF::move(strides), modifier }, RendererBufferFormat::Usage::Rendering), m_surface->surfaceID());
}

AcceleratedSurface::RenderTargetTexture::~RenderTargetTexture() = default;

#endif // PLATFORM(GTK) || ENABLE(WPE_PLATFORM)

#if USE(WPE_RENDERER)
std::unique_ptr<AcceleratedSurface::RenderTarget> AcceleratedSurface::RenderTargetWPEBackend::create(AcceleratedSurface& surface, const IntSize& initialSize, UnixFileDescriptor&& hostFD)
{
    return makeUnique<RenderTargetWPEBackend>(surface, initialSize, WTF::move(hostFD));
}

AcceleratedSurface::RenderTargetWPEBackend::RenderTargetWPEBackend(AcceleratedSurface& surface, const IntSize& initialSize, UnixFileDescriptor&& hostFD)
    : RenderTarget(surface, initialSize)
{
    ASSERT(hostFD, "RenderTargetWPEBackend created with invalid host FD");
    m_backend = wpe_renderer_backend_egl_target_create(hostFD.release());
    static struct wpe_renderer_backend_egl_target_client s_client = {
        // frame_complete
        [](void* data) {
            auto& surface = *reinterpret_cast<AcceleratedSurface*>(data);
            surface.frameDone();
        },
        // padding
        nullptr,
        nullptr,
        nullptr,
        nullptr
    };
    wpe_renderer_backend_egl_target_set_client(m_backend, &s_client, const_cast<AcceleratedSurface*>(&surface));
    wpe_renderer_backend_egl_target_initialize(m_backend, downcast<PlatformDisplayLibWPE>(PlatformDisplay::sharedDisplay()).backend(),
        std::max(1, m_size.width()), std::max(1, m_size.height()));
}

AcceleratedSurface::RenderTargetWPEBackend::~RenderTargetWPEBackend()
{
#if WPE_CHECK_VERSION(1, 9, 1)
    // libwpe 1.9.1 introduced an additional ::deinitialize function, which
    // may be called some time before destruction. As there is no better place
    // to invoke it at the moment, do it right before destroying the object.
    wpe_renderer_backend_egl_target_deinitialize(m_backend);
#endif

    wpe_renderer_backend_egl_target_destroy(m_backend);
}

uint64_t AcceleratedSurface::RenderTargetWPEBackend::window() const
{
    // EGLNativeWindowType changes depending on the EGL implementation: reinterpret_cast works
    // for pointers (only if they are 64-bit wide and not for other cases), and static_cast for
    // numeric types (and when needed they get extended to 64-bit) but not for pointers. Using
    // a plain C cast expression in this one instance works in all cases.
    static_assert(sizeof(EGLNativeWindowType) <= sizeof(uint64_t), "EGLNativeWindowType must not be longer than 64 bits.");
    return (uint64_t)wpe_renderer_backend_egl_target_get_native_window(m_backend);
}

void AcceleratedSurface::RenderTargetWPEBackend::resize(const IntSize& size)
{
    m_size = size;
    wpe_renderer_backend_egl_target_resize(m_backend, std::max(1, m_size.width()), std::max(1, m_size.height()));
    m_skiaSurface = nullptr;
}

void AcceleratedSurface::RenderTargetWPEBackend::willRenderFrame()
{
    if (m_surface->useSkia() && !m_skiaSurface) {
        GLint fbo;
        glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fbo);
        createSkiaSurfaceForFramebuffer(fbo);
    }
    wpe_renderer_backend_egl_target_frame_will_render(m_backend);
}

void AcceleratedSurface::RenderTargetWPEBackend::didRenderFrame()
{
    wpe_renderer_backend_egl_target_frame_rendered(m_backend);
}
#endif

#if OS(QNX)
std::unique_ptr<AcceleratedSurface::RenderTarget> AcceleratedSurface::RenderTargetDirectBB10::create(AcceleratedSurface& surface, const WebCore::IntSize& size)
{
    return std::unique_ptr<RenderTarget>(new RenderTargetDirectBB10(surface, size));
}

AcceleratedSurface::RenderTargetDirectBB10::RenderTargetDirectBB10(AcceleratedSurface& surface, const WebCore::IntSize& size)
    : RenderTarget(surface, size)
{
    WTFLogAlways("BB10 direct: ctor start");
    screen_context_t screenContext = nullptr;
    if (screen_create_context(&screenContext, SCREEN_APPLICATION_CONTEXT) != 0) {
        WTFLogAlways("BB10 direct: screen context failed: %s", strerror(errno));
        return;
    }
    m_screenContext = screenContext;
    WTFLogAlways("BB10 direct: screen context %p", screenContext);

    screen_window_t window = nullptr;
    if (screen_create_window_type(&window, screenContext, SCREEN_CHILD_WINDOW) != 0) {
        WTFLogAlways("BB10 direct: window failed: %s", strerror(errno));
        return;
    }
    m_window = window;
    WTFLogAlways("BB10 direct: window %p", window);

    const char* group = getenv("BB10_DIRECT_GROUP");
    if (group && *group && screen_join_window_group(window, group) != 0)
        WTFLogAlways("BB10 direct: join '%s' failed: %s", group, strerror(errno));

    int windowSize[2] = { std::max(1, size.width()), std::max(1, size.height()) };
    int format = SCREEN_FORMAT_RGBA8888;
    int usage = SCREEN_USAGE_OPENGL_ES2 | SCREEN_USAGE_WRITE;
    int position[2] = { 0, 0 };
    // Above the UI process page window, but never sensitive: input stays with
    // the UI process window and reaches the page through the normal path.
    int zorder = 2;
    screen_set_window_property_iv(window, SCREEN_PROPERTY_SIZE, windowSize);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_FORMAT, &format);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_USAGE, &usage);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_POSITION, position);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_ZORDER, &zorder);
    screen_create_window_buffers(window, 2);
    int sensitivity = SCREEN_SENSITIVITY_NEVER;
    screen_set_window_property_iv(window, SCREEN_PROPERTY_SENSITIVITY, &sensitivity);
    int visible = 1;
    screen_set_window_property_iv(window, SCREEN_PROPERTY_VISIBLE, &visible);
    m_geometryTimer = g_timeout_add(250, updateGeometryCallback, this);
    WTFLogAlways("BB10 direct: window created group='%s' size=%dx%d visible=%d", group ? group : "", windowSize[0], windowSize[1], visible);
}

gboolean AcceleratedSurface::RenderTargetDirectBB10::updateGeometryCallback(gpointer userData)
{
    auto* target = static_cast<RenderTargetDirectBB10*>(userData);
    if (!target->m_window)
        return G_SOURCE_CONTINUE;
    const char* group = getenv("BB10_DIRECT_GROUP");
    gchar* name = g_strdup_printf("bb10-direct-geometry-%s.txt", group ? group : "default");
    gchar* path = g_build_filename(g_get_tmp_dir(), name, NULL);
    gchar* contents = nullptr;
    if (g_file_get_contents(path, &contents, nullptr, nullptr)) {
        int x = 0, y = 0, width = 0, height = 0, visible = 1;
        if (sscanf(contents, "%d %d %d %d %d", &x, &y, &width, &height, &visible) == 5
            && (x != target->m_appliedGeometry[0] || y != target->m_appliedGeometry[1]
                || width != target->m_appliedGeometry[2] || height != target->m_appliedGeometry[3]
                || visible != target->m_appliedGeometry[4])) {
            target->m_appliedGeometry[0] = x; target->m_appliedGeometry[1] = y;
            target->m_appliedGeometry[2] = width; target->m_appliedGeometry[3] = height;
            target->m_appliedGeometry[4] = visible;
            WTFLogAlways("BB10 direct: geometry %d,%d %dx%d visible=%d", x, y, width, height, visible);
            auto window = (screen_window_t)target->m_window;
            int position[2] = { x, y };
            screen_set_window_property_iv(window, SCREEN_PROPERTY_POSITION, position);
            if (width > 0 && height > 0) {
                int windowSize[2] = { width, height };
                screen_set_window_property_iv(window, SCREEN_PROPERTY_SIZE, windowSize);
            }
            screen_set_window_property_iv(window, SCREEN_PROPERTY_VISIBLE, &visible);
        }
        g_free(contents);
    }
    g_free(path);
    g_free(name);
    return G_SOURCE_CONTINUE;
}

AcceleratedSurface::RenderTargetDirectBB10::~RenderTargetDirectBB10()
{
    if (m_geometryTimer) {
        g_source_remove(m_geometryTimer);
        m_geometryTimer = 0;
    }
    if (m_fbo)
        glDeleteFramebuffers(1, &m_fbo);
    if (m_colorBuffer)
        glDeleteRenderbuffers(1, &m_colorBuffer);
    if (m_display && m_surface)
        eglDestroySurface((EGLDisplay)m_display, (EGLSurface)m_surface);
    if (m_window)
        screen_destroy_window((screen_window_t)m_window);
    if (m_screenContext)
        screen_destroy_context((screen_context_t)m_screenContext);
}

void AcceleratedSurface::RenderTargetDirectBB10::willRenderFrame()
{
    EGLDisplay display = eglGetCurrentDisplay();
    EGLContext context = eglGetCurrentContext();
    m_display = display;
    if (display == EGL_NO_DISPLAY || context == EGL_NO_CONTEXT)
        return;

    if (!m_surface) {
        // A pbuffer, not the Screen window: EGL must never own the Screen
        // buffers (posting an EGL-owned buffer corrupts the driver heap).
        // The config must match the context's config or eglMakeCurrent
        // fails with EGL_BAD_MATCH.
        EGLConfig config = nullptr;
        EGLint configId = 0;
        if (eglQueryContext(display, context, EGL_CONFIG_ID, &configId)) {
            EGLint configCount = 0;
            eglGetConfigs(display, nullptr, 0, &configCount);
            Vector<EGLConfig> configs(configCount);
            eglGetConfigs(display, configs.mutableSpan().data(), configCount, &configCount);
            for (auto candidate : configs) {
                EGLint id = 0;
                if (eglGetConfigAttrib(display, candidate, EGL_CONFIG_ID, &id) && id == configId) {
                    config = candidate;
                    break;
                }
            }
        }
        if (config) {
            EGLint pbufferAttrs[] = {
                EGL_WIDTH, m_size.width(),
                EGL_HEIGHT, m_size.height(),
                EGL_NONE
            };
            m_surface = eglCreatePbufferSurface(display, config, pbufferAttrs);
        }
        WTFLogAlways("BB10 direct: pbuffer=%p err=0x%x", m_surface, eglGetError());
    }

    EGLSurface surface = (EGLSurface)m_surface;
    if (surface != EGL_NO_SURFACE) {
        if (!eglMakeCurrent(display, surface, surface, context))
            WTFLogAlways("BB10 direct: makeCurrent failed 0x%x", eglGetError());
    } else if (!eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, context)) {
        WTFLogAlways("BB10 direct: surfaceless makeCurrent failed 0x%x", eglGetError());
        return;
    }

    if (!m_fbo) {
        glGenFramebuffers(1, &m_fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, m_fbo);
        glGenRenderbuffers(1, &m_colorBuffer);
        glBindRenderbuffer(GL_RENDERBUFFER, m_colorBuffer);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, m_size.width(), m_size.height());
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, m_colorBuffer);
        WTFLogAlways("BB10 direct: fbo=%u status=0x%x", m_fbo, glCheckFramebufferStatus(GL_FRAMEBUFFER));
    }
    glBindFramebuffer(GL_FRAMEBUFFER, m_fbo);
    createSkiaSurfaceForFramebuffer(m_fbo);
}

void AcceleratedSurface::RenderTargetDirectBB10::didRenderFrame()
{
    // Presentation happens in sendFrame(), where the damage rectangles are
    // known.
}

void AcceleratedSurface::RenderTargetDirectBB10::sendFrame(Vector<WebCore::IntRect, 1>&& damageRects)
{
    if (!m_fbo || !m_window)
        return;
    // Present every frame: the readback below is the only way this driver
    // shows the content, and early frames come with empty damage.
    UNUSED_PARAM(damageRects);
    m_presentedOnce = true;

    screen_buffer_t buffers[2] = { nullptr, nullptr };
    if (screen_get_window_property_pv((screen_window_t)m_window, SCREEN_PROPERTY_RENDER_BUFFERS, (void**)buffers) != 0)
        return;
    screen_buffer_t target = buffers[m_bufferIndex & 1];
    if (!target)
        return;
    void* pixels = nullptr;
    int stride = 0;
    screen_get_buffer_property_pv(target, SCREEN_PROPERTY_POINTER, &pixels);
    screen_get_buffer_property_iv(target, SCREEN_PROPERTY_STRIDE, &stride);
    int width = m_size.width();
    int height = m_size.height();
    if (!pixels || stride <= 0)
        return;

    static Vector<unsigned char> rgba;
    size_t needed = (size_t)width * (size_t)height * 4;
    if (rgba.size() < needed)
        rgba.grow(needed);

    glBindFramebuffer(GL_FRAMEBUFFER, m_fbo);
    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, rgba.mutableSpan().data());
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    // glReadPixels is bottom-up and RGBA; Screen buffers are top-down RGBA8888.
    for (int y = 0; y < height; ++y) {
        const unsigned char* src = rgba.span().data() + (size_t)y * (size_t)width * 4;
        unsigned char* dst = static_cast<unsigned char*>(pixels) + (size_t)(height - 1 - y) * (size_t)stride;
        for (int x = 0; x < width; ++x) {
            dst[x * 4 + 0] = src[x * 4 + 2];
            dst[x * 4 + 1] = src[x * 4 + 1];
            dst[x * 4 + 2] = src[x * 4 + 0];
            dst[x * 4 + 3] = src[x * 4 + 3];
        }
    }

    int dirty[4] = { 0, 0, width, height };
    int rc = screen_post_window((screen_window_t)m_window, target, 1, dirty, 0);
    static int loggedPost = 0;
    if (loggedPost < 3) {
        ++loggedPost;
        WTFLogAlways("BB10 direct: post rc=%d errno=%d index=%d", rc, rc ? errno : 0, m_bufferIndex & 1);
    }
    m_bufferIndex ^= 1;
}


#endif

AcceleratedSurface::SwapChain::SwapChain(AcceleratedSurface& surface)
    : m_surface(surface)
{
#if PLATFORM(GTK) || ENABLE(WPE_PLATFORM)
    if (!m_surface->hardwareAccelerationEnabled()) {
        m_type = Type::SharedMemory;
        return;
    }
#endif

    auto& display = PlatformDisplay::sharedDisplay();
    switch (display.type()) {
#if PLATFORM(GTK) || ENABLE(WPE_PLATFORM)
    case PlatformDisplay::Type::Surfaceless:
        if (display.eglExtensions().MESA_image_dma_buf_export && WebProcess::singleton().rendererBufferTransportMode().contains(RendererBufferTransportMode::Hardware))
            m_type = Type::Texture;
        else
            m_type = Type::SharedMemory;
        break;
#if OS(QNX)
    case PlatformDisplay::Type::Default:
        // Direct rendering (WebProcess owns a Screen window in the shell
        // group) is opt-in: on the Adreno driver eglSwapBuffers and
        // eglPostSubBufferNV do not present and posting the EGL buffer from
        // the WebProcess corrupts its heap. The shared-memory path presents
        // reliably (verified on device), so it is the default.
        m_type = (getenv("BB10_DIRECT_GROUP") && getenv("BB10_DIRECT")) ? Type::BB10Direct : Type::SharedMemory;
        WTFLogAlways("BB10 swap chain: group=%s type=%d", getenv("BB10_DIRECT_GROUP") ? getenv("BB10_DIRECT_GROUP") : "", (int)m_type);
        break;
#endif
#if USE(GBM)
    case PlatformDisplay::Type::GBM:
        if (display.eglExtensions().EXT_image_dma_buf_import) {
            m_type = Type::EGLImage;
            setupBufferFormat();
        } else
            m_type = Type::SharedMemory;
        break;
#endif
#if OS(ANDROID)
    case PlatformDisplay::Type::Android:
    case PlatformDisplay::Type::Default:
        m_type = Type::EGLImage;
        setupBufferFormat();
        break;
#endif
#else
    case PlatformDisplay::Type::Surfaceless:
#if USE(GBM)
    case PlatformDisplay::Type::GBM:
#endif
        break;
#endif // PLATFORM(GTK) || ENABLE(WPE_PLATFORM)
#if USE(WPE_RENDERER)
    case PlatformDisplay::Type::WPE:
        m_type = Type::WPEBackend;
        Ref webPage { m_surface->m_webPage };
        m_initialSize = webPage->size();
        m_initialSize.scale(webPage->deviceScaleFactor());
        m_hostFD = webPage->hostFileDescriptor();
        break;
#endif
#if PLATFORM(GTK)
    case PlatformDisplay::Type::Default:
        break;
#endif // PLATFORM(GTK)

    }
}

#if (PLATFORM(GTK) || ENABLE(WPE_PLATFORM)) && (USE(GBM) || OS(ANDROID))
void AcceleratedSurface::SwapChain::setupBufferFormat()
{
    if (m_type != Type::EGLImage)
        return;

    auto isOpaqueFormat = [](FourCC fourcc) -> bool {
        return fourcc != DRM_FORMAT_ARGB8888
            && fourcc != DRM_FORMAT_RGBA8888
            && fourcc != DRM_FORMAT_ABGR8888
            && fourcc != DRM_FORMAT_BGRA8888
            && fourcc != DRM_FORMAT_ARGB2101010
            && fourcc != DRM_FORMAT_ABGR2101010
            && fourcc != DRM_FORMAT_ARGB16161616F
            && fourcc != DRM_FORMAT_ABGR16161616F;
    };

    Ref webPage { m_surface->m_webPage };
    bool isOpaque = m_surface->isOpaque();

    // The preferred formats vector is sorted by usage, but all formats for the same usage has the same priority.
    Locker locker { m_bufferFormatLock };
    BufferFormat newBufferFormat;
    const auto& supportedFormats = PlatformDisplay::sharedDisplay().bufferFormats();
    for (const auto& bufferFormat : webPage->preferredBufferFormats()) {

        auto matchesOpacity = false;
        for (const auto& format : supportedFormats) {
            auto index = bufferFormat.formats.findIf([&](const auto& item) {
                return format.fourcc == item.fourcc;
            });
            if (index != notFound) {
                const auto& preferredFormat = bufferFormat.formats[index];

                matchesOpacity = isOpaqueFormat(preferredFormat.fourcc) == isOpaque;
                if (!matchesOpacity && newBufferFormat.fourcc)
                    continue;

                newBufferFormat.usage = bufferFormat.usage;
                newBufferFormat.fourcc = preferredFormat.fourcc;
#if USE(GBM)
                newBufferFormat.drmDevice = bufferFormat.drmDevice;
                if (preferredFormat.modifiers[0] == DRM_FORMAT_MOD_INVALID)
                    newBufferFormat.modifiers = preferredFormat.modifiers;
                else {
                    newBufferFormat.modifiers = WTF::compactMap(preferredFormat.modifiers, [&format](uint64_t modifier) -> std::optional<uint64_t> {
                        if (format.modifiers.contains(modifier))
                            return modifier;
                        return std::nullopt;
                    });
                }
#endif // USE(GBM)

                if (matchesOpacity)
                    break;
            }
        }

        if (newBufferFormat.fourcc && matchesOpacity)
            break;
    }

    if (!newBufferFormat.fourcc || newBufferFormat == m_bufferFormat)
        return;

#if USE(GBM)
    if (!newBufferFormat.drmDevice.isNull()) {
        if (newBufferFormat.drmDevice == m_bufferFormat.drmDevice && newBufferFormat.usage == m_bufferFormat.usage)
            newBufferFormat.gbmDevice = m_bufferFormat.gbmDevice;
        else {
            auto nodeType = newBufferFormat.usage == RendererBufferFormat::Usage::Scanout ? DRMDeviceManager::NodeType::Primary : DRMDeviceManager::NodeType::Render;
            newBufferFormat.gbmDevice = DRMDeviceManager::singleton().gbmDevice(newBufferFormat.drmDevice, nodeType);
        }
    }
#endif // USE(GBM)

    m_bufferFormat = WTF::move(newBufferFormat);
    m_bufferFormatChanged = true;
}
#endif // USE(GBM) || OS(ANDROID)

bool AcceleratedSurface::SwapChain::resize(const IntSize& size)
{
    if (m_size == size)
        return false;

    m_size = size;
#if USE(WPE_RENDERER)
    if (m_type == Type::WPEBackend) {
        static_cast<RenderTargetWPEBackend*>(m_lockedTargets[0].get())->resize(m_size);
        return true;
    }
#endif
    reset();
    return true;
}

bool AcceleratedSurface::SwapChain::handleBufferFormatChangeIfNeeded()
{
#if (PLATFORM(GTK) || ENABLE(WPE_PLATFORM)) && (USE(GBM) || OS(ANDROID))
    if (m_type == Type::EGLImage) {
        Locker locker { m_bufferFormatLock };
        if (m_bufferFormatChanged) {
            reset();
            m_bufferFormatChanged = false;
            return true;
        }
    }
#endif
    return false;
}

std::unique_ptr<AcceleratedSurface::RenderTarget> AcceleratedSurface::SwapChain::createTarget() const
{
    switch (m_type) {
#if PLATFORM(GTK) || ENABLE(WPE_PLATFORM)
#if USE(GBM) || OS(ANDROID)
    case Type::EGLImage: {
        Locker locker { m_bufferFormatLock };
        return RenderTargetEGLImage::create(m_surface.get(), m_size, m_bufferFormat);
    }
#endif
    case Type::Texture:
        return RenderTargetTexture::create(m_surface.get(), m_size);
    case Type::SharedMemory:
        return RenderTargetSHMImage::create(m_surface.get(), m_size);
#endif
#if USE(WPE_RENDERER)
    case Type::WPEBackend:
        ASSERT_NOT_REACHED();
        break;
#endif
#if OS(QNX)
    case Type::BB10Direct:
        return RenderTargetDirectBB10::create(m_surface.get(), m_size);
#endif
    case Type::Invalid:
        break;
    }
    return nullptr;
}

AcceleratedSurface::RenderTarget* AcceleratedSurface::SwapChain::nextTarget()
{
    WTFLogAlways("BB10 nextTarget: type=%d free=%u locked=%u", (int)m_type, (unsigned)m_freeTargets.size(), (unsigned)m_lockedTargets.size());
#if OS(QNX)
    if (m_type == Type::BB10Direct) {
        // One Screen window with its own double buffering is enough.
        if (m_lockedTargets.isEmpty()) {
            auto target = createTarget();
            if (!target)
                return nullptr;
            m_lockedTargets.append(WTF::move(target));
        }
        return m_lockedTargets[0].get();
    }
#endif
#if USE(WPE_RENDERER)
    if (m_type == Type::WPEBackend)
        return m_lockedTargets[0].get();
#endif

    if (m_freeTargets.isEmpty()) {
        ASSERT(m_lockedTargets.size() < s_maximumBuffers);

        unsigned targetsToCreate = 1;
        if (!m_initialTargetsCreated) {
            targetsToCreate = s_initialBuffers;
            m_initialTargetsCreated = true;
        }

#if ENABLE(WPE_PLATFORM)
        WebProcess::singleton().parentProcessConnection()->send(Messages::AcceleratedBackingStore::DidChangeBufferConfiguration(m_lockedTargets.size() + targetsToCreate), m_surface->surfaceID());
#endif

        WTFLogAlways("BB10 nextTarget: creating %u targets", targetsToCreate);
        for (unsigned i = 0; i < targetsToCreate; ++i) {
            WTFLogAlways("BB10 nextTarget: createTarget %u", i);
            if (auto target = createTarget())
                m_freeTargets.append(WTF::move(target));
        }

#if ENABLE(WPE_PLATFORM)
        if (m_freeTargets.size() != targetsToCreate)
            WebProcess::singleton().parentProcessConnection()->send(Messages::AcceleratedBackingStore::DidChangeBufferConfiguration(m_lockedTargets.size() + m_freeTargets.size()), m_surface->surfaceID());
#endif
    }

    if (m_freeTargets.isEmpty())
        return nullptr;

    auto target = m_freeTargets.takeLast();
    m_lockedTargets.insert(0, WTF::move(target));
    return m_lockedTargets[0].get();
}

void AcceleratedSurface::SwapChain::releaseTarget(RendererBufferIdentifier targetID, UnixFileDescriptor&& releaseFence)
{
#if USE(WPE_RENDERER)
    ASSERT(m_type != Type::WPEBackend);
#endif

    auto index = m_lockedTargets.reverseFindIf([targetID](const auto& item) {
        return item->id() == targetID;
    });
    if (index != notFound) {
        m_lockedTargets[index]->setReleaseFenceFD(WTF::move(releaseFence));
        m_freeTargets.insert(0, WTF::move(m_lockedTargets[index]));
        m_lockedTargets.removeAt(index);
    }
}

void AcceleratedSurface::SwapChain::reset()
{
#if ENABLE(WPE_PLATFORM)
    WebProcess::singleton().parentProcessConnection()->send(Messages::AcceleratedBackingStore::DidChangeBufferConfiguration(0), m_surface->surfaceID());
#endif

    m_lockedTargets.clear();
    m_freeTargets.clear();
    m_initialTargetsCreated = false;
}

void AcceleratedSurface::SwapChain::releaseUnusedBuffers()
{
#if USE(WPE_RENDERER)
    ASSERT(m_type != Type::WPEBackend);
#endif

#if ENABLE(WPE_PLATFORM)
    WebProcess::singleton().parentProcessConnection()->send(Messages::AcceleratedBackingStore::DidChangeBufferConfiguration(m_lockedTargets.size()), m_surface->surfaceID());
#endif

    m_freeTargets.clear();
}

#if USE(WPE_RENDERER)
uint64_t AcceleratedSurface::SwapChain::window()
{
    ASSERT(m_type == Type::WPEBackend);
    if (m_lockedTargets.isEmpty())
        m_lockedTargets.append(RenderTargetWPEBackend::create(m_surface.get(), m_initialSize, WTF::move(m_hostFD)));
    return static_cast<RenderTargetWPEBackend*>(m_lockedTargets[0].get())->window();
}
#endif

#if ENABLE(DAMAGE_TRACKING)
void AcceleratedSurface::SwapChainDamageTracker::recordFrameDamage(Damage&& damage, AccumulateIntoSwapChain accumulate)
{
    m_frameDamage = WTF::move(damage);

    // Add this frame's damage to every target, so each one repaints what changed since it was last
    // rendered. This must happen on record rather than on read, since a frame that never reads its
    // damage still has to contribute to the other targets.
    if (accumulate == AccumulateIntoSwapChain::Yes) {
        m_swapChain.forEachTarget([&](RenderTarget& target) {
            target.addDamage(*m_frameDamage);
        });
    }
}

Vector<IntRect, 1> AcceleratedSurface::SwapChainDamageTracker::takeFrameDamageRects()
{
    if (!m_frameDamage)
        return { };

    const auto frameDamage = *std::exchange(m_frameDamage, std::nullopt);
    if (frameDamage.mode() != Damage::Mode::Rectangles || m_swapChain.size().isEmpty())
        return frameDamage.rects();

    // The frame damage is fine-grained, because the compositing restriction needs it that way, but the
    // platform only wants a bounded number of rects. Merge it down to the threshold here, which is the
    // only thing the threshold bounds.
    Damage platformDamage(m_swapChain.size(), Damage::Mode::Rectangles, m_rectangleThreshold);
    platformDamage.add(frameDamage);
    return platformDamage.rects();
}

void AcceleratedSurface::SwapChainDamageTracker::didPresent(RenderTarget& target, TargetContents targetContents)
{
    if (targetContents == TargetContents::Invalid) {
        // Nothing was drawn, so drop the record and let the target's next use repaint it fully.
        target.setDamage(std::nullopt);
        return;
    }

    // The target is now current, so start a fresh, empty record. NoMaxRectangles keeps the grid as
    // fine as the mode allows, since on a wide, short surface the threshold would collapse it into a
    // few full-height cells.
    target.setDamage(Damage(m_swapChain.size(), needsFineGrainedDamage() ? Damage::Mode::Rectangles : Damage::Mode::BoundingBox, Damage::NoMaxRectangles));
}
#endif

bool AcceleratedSurface::shouldPaintMirrored() const
{
    switch (m_swapChain.type()) {
    case SwapChain::Type::Invalid:
        return false;
#if PLATFORM(GTK) || ENABLE(WPE_PLATFORM)
    case SwapChain::Type::Texture:
#if USE(GBM) || OS(ANDROID)
    case SwapChain::Type::EGLImage:
#endif
#if PLATFORM(GTK) && !USE(GTK4)
        return true;
#else
        return false;
#endif
    case SwapChain::Type::SharedMemory:
        return false;
#endif
#if USE(WPE_RENDERER)
    case SwapChain::Type::WPEBackend:
        return true;
#endif
#if OS(QNX)
    case SwapChain::Type::BB10Direct:
        return false;
#endif
    }

    RELEASE_ASSERT_NOT_REACHED();
}

#if PLATFORM(WPE) && ENABLE(WPE_PLATFORM) && (USE(GBM) || OS(ANDROID))
void AcceleratedSurface::preferredBufferFormatsDidChange()
{
    m_swapChain.setupBufferFormat();
}
#endif

void AcceleratedSurface::visibilityDidChange(bool isVisible)
{
    if (m_isVisible == isVisible)
        return;

    m_isVisible = isVisible;

    // m_releaseUnusedBuffersTimer is owned by, and fires on, the compositing run loop; it must be
    // created, started and stopped there. visibilityDidChange() is called on the main thread (from
    // ThreadedCompositor::suspend()/resume()), so hop to the compositing run loop.
    RefPtr compositingRunLoop = m_compositingRunLoop;
    if (!compositingRunLoop)
        return;

    compositingRunLoop->dispatch([protectedThis = Ref { *this }, isVisible] {
        auto& timer = protectedThis->m_releaseUnusedBuffersTimer;
        if (isVisible) {
            if (timer)
                timer->stop();
            return;
        }

        // Without targets there is nothing to release, or the surface was already invalidated.
        if (protectedThis->m_swapChain.isEmpty())
            return;

        if (!timer) {
            timer = makeUnique<RunLoop::Timer>(RunLoop::currentSingleton(), "AcceleratedSurface::ReleaseUnusedBuffersTimer"_s, protectedThis.ptr(), &AcceleratedSurface::releaseUnusedBuffersTimerFired);
#if USE(GLIB_EVENT_LOOP)
            timer->setPriority(RunLoopSourcePriority::ReleaseUnusedResourcesTimer);
#endif
        }
        static const Seconds releaseUnusedBuffersDelay = 10_s;
        timer->startOneShot(releaseUnusedBuffersDelay);
    });
}

void AcceleratedSurface::backgroundColorDidChange()
{
    ASSERT(RunLoop::isMain());
    Ref webPage = m_webPage;
    const auto& color = webPage->backgroundColor();

    bool wasOpaque = this->isOpaque();
    {
        Locker locker { m_backgroundColorLock };
        m_backgroundColor = color;
    }
    bool isOpaque = this->isOpaque();
    if (isOpaque == wasOpaque)
        return;

#if (PLATFORM(GTK) || ENABLE(WPE_PLATFORM)) && (USE(GBM) || OS(ANDROID))
    m_swapChain.setupBufferFormat();
#endif
}

void AcceleratedSurface::releaseUnusedBuffersTimerFired()
{
    m_swapChain.releaseUnusedBuffers();
}

void AcceleratedSurface::didCreateCompositingRunLoop(RunLoop& runLoop)
{
#if USE(WPE_RENDERER)
    if (m_swapChain.type() == SwapChain::Type::WPEBackend)
        return;
#endif

    m_compositingRunLoop = &runLoop;
#if PLATFORM(GTK) || ENABLE(WPE_PLATFORM)
    WebProcess::singleton().parentProcessConnection()->addMessageReceiver(runLoop, *this, Messages::AcceleratedSurface::messageReceiverName(), m_id);
#endif
}

void AcceleratedSurface::willDestroyCompositingRunLoop()
{
    m_frameCompleteHandler = nullptr;

#if USE(WPE_RENDERER)
    if (m_swapChain.type() == SwapChain::Type::WPEBackend)
        return;
#endif

    m_compositingRunLoop = nullptr;
#if PLATFORM(GTK) || ENABLE(WPE_PLATFORM)
    WebProcess::singleton().parentProcessConnection()->removeMessageReceiver(Messages::AcceleratedSurface::messageReceiverName(), m_id);
#endif
}

void AcceleratedSurface::willDestroyGLContext()
{
    m_releaseUnusedBuffersTimer = nullptr;
    m_pendingFrameNotifyTargets.clear();
    m_target = nullptr;
    m_swapChain.reset();
}

uint64_t AcceleratedSurface::window()
{
#if USE(WPE_RENDERER)
    if (m_swapChain.type() == SwapChain::Type::WPEBackend)
        return m_swapChain.window();
#endif
    return 0;
}

bool AcceleratedSurface::isOpaque() const
{
    ASSERT(RunLoop::isMain());
    Locker locker { m_backgroundColorLock };
    return !m_backgroundColor || m_backgroundColor->isOpaque();
}

SkCanvas* AcceleratedSurface::canvas()
{
    if (!m_useSkia)
        return nullptr;

    if (auto* surface = m_target ? m_target->skiaSurface() : nullptr)
        return surface->getCanvas();

    return nullptr;
}

void AcceleratedSurface::willRenderFrame(const IntSize& size)
{
    bool sizeDidChange = m_swapChain.resize(size);
    bool bufferFormatChanged = m_swapChain.handleBufferFormatChangeIfNeeded();
    if (sizeDidChange || bufferFormatChanged) {
        m_pendingFrameNotifyTargets.clear();
#if ENABLE(DAMAGE_TRACKING)
        m_damageTracker.reset();
#endif
    }

    m_target = m_swapChain.nextTarget();
    if (m_target)
        m_target->willRenderFrame();

    if (sizeDidChange && !m_useSkia)
        glViewport(0, 0, size.width(), size.height());
}

std::optional<Color> AcceleratedSurface::backgroundColor()
{
    Locker locker { m_backgroundColorLock };
    return m_backgroundColor;
}

std::optional<SkColor> AcceleratedSurface::skiaClearColor(const OptionSet<WebCore::CompositionReason>& reasons)
{
    const auto backgroundColor = this->backgroundColor();
    if (backgroundColor && !backgroundColor->isOpaque())
        return SK_ColorTRANSPARENT;

    if (reasons.contains(CompositionReason::AsyncScrolling))
        return backgroundColor ? SkColor(*backgroundColor) : SK_ColorWHITE;

    return std::nullopt;
}

void AcceleratedSurface::clear(const OptionSet<WebCore::CompositionReason>& reasons)
{
    if (m_useSkia) {
        if (auto clearColor = skiaClearColor(reasons)) {
            if (auto* canvas = this->canvas())
                canvas->clear(*clearColor);
        }
        return;
    }

    const auto backgroundColor = this->backgroundColor();
    if (backgroundColor && !backgroundColor->isOpaque()) {
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT);
        return;
    }

    if (reasons.contains(CompositionReason::AsyncScrolling)) {
        if (backgroundColor) {
            auto [r, g, b, a] = backgroundColor->toResolvedColorComponentsInColorSpace(WebCore::ColorSpace::SRGB);
            glClearColor(r, g, b, a);
        } else
            glClearColor(1, 1, 1, 1);
        glClear(GL_COLOR_BUFFER_BIT);
    }
}

void AcceleratedSurface::didRenderFrame(TargetContents targetContents)
{
    g_printerr("AcceleratedSurface::didRenderFrame target=%d\n", (int)targetContents);
#if PLATFORM(GTK) || PLATFORM(WPE)
    TraceScope traceScope(WaitForCompositionCompletionStart, WaitForCompositionCompletionEnd);
#endif

    if (!m_target)
        return;

    if (usesGL())
        m_target->sync(m_useExplicitSync);

    Vector<IntRect, 1> damageRects;
#if ENABLE(DAMAGE_TRACKING)
    m_damageTracker.didPresent(*m_target, targetContents);
    damageRects = m_damageTracker.takeFrameDamageRects();
#else
    UNUSED_PARAM(targetContents);
#endif

    m_target->didRenderFrame();
    m_pendingFrameNotifyTargets.insert(0, { m_target, WTF::move(damageRects) });
    m_target = nullptr;
}

void AcceleratedSurface::sendFrame()
{
    g_printerr("AcceleratedSurface::sendFrame\n");
    if (m_pendingFrameNotifyTargets.isEmpty())
        return;

    auto [target, damageRects] = m_pendingFrameNotifyTargets.takeLast();
    target->sendFrame(WTF::move(damageRects));
}

#if ENABLE(DAMAGE_TRACKING)
const std::optional<Damage>& AcceleratedSurface::renderTargetDamage()
{
    static std::optional<Damage> nulloptDamage;
    return m_target ? m_damageTracker.damageSinceTargetWasLastCurrent(*m_target) : nulloptDamage;
}
#endif

#if PLATFORM(GTK) || ENABLE(WPE_PLATFORM)
void AcceleratedSurface::releaseBuffer(RendererBufferIdentifier targetID, UnixFileDescriptor&& releaseFence)
{
#if USE(WPE_RENDERER)
    ASSERT(m_swapChain.type() != SwapChain::Type::WPEBackend);
#endif
    m_swapChain.releaseTarget(targetID, WTF::move(releaseFence));
}
#endif

void AcceleratedSurface::frameDone()
{
    if (m_frameCompleteHandler)
        m_frameCompleteHandler();
}

} // namespace WebKit

#endif // USE(COORDINATED_GRAPHICS)
