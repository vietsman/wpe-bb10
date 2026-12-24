/*
 * Copyright (C) 2024 Igalia S.L.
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
 * THIS SOFTWARE IS PROVIDED BY APPLE COMPUTER, INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE COMPUTER, INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "config.h"

#if OS(QNX)
#include <dlfcn.h>
#endif
#include "PlatformDisplay.h"

#if USE(SKIA)
#include "FontRenderOptions.h"
#include "GLContext.h"

WTF_IGNORE_WARNINGS_IN_THIRD_PARTY_CODE_BEGIN
#include <skia/core/SkColorSpace.h>
#include <skia/core/SkExecutor.h>
#include <skia/gpu/ganesh/GrBackendSurface.h>
#include <skia/gpu/ganesh/SkSurfaceGanesh.h>
#include <skia/gpu/ganesh/gl/GrGLBackendSurface.h>
#include <skia/gpu/ganesh/gl/GrGLDirectContext.h>
#include <skia/gpu/ganesh/gl/GrGLAssembleInterface.h>
#include <skia/gpu/ganesh/gl/GrGLInterface.h>

#if USE(LIBEPOXY)
#include <epoxy/egl.h>
#include <skia/gpu/ganesh/gl/epoxy/GrGLMakeEpoxyEGLInterface.h>
#else
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <skia/gpu/ganesh/gl/egl/GrGLMakeEGLInterface.h>
#endif
WTF_IGNORE_WARNINGS_IN_THIRD_PARTY_CODE_END

#include <wtf/MemoryPressureHandler.h>
#include <wtf/NeverDestroyed.h>
#include <wtf/RAMSize.h>
#include <wtf/ThreadSafeWeakPtr.h>
#include <wtf/text/StringToIntegerConversion.h>

#if USE(LIBDRM)
#include <fcntl.h>
#include <unistd.h>
#include <wtf/unix/UnixFileDescriptor.h>
#include <xf86drm.h>
#endif

namespace WebCore {

#if PLATFORM(GTK) || PLATFORM(WPE)
#if CPU(X86) || CPU(X86_64)
// On x86 ot x86_64 we need at least 8 samples for the antialiasing result to be similar
// to non MSAA.
static const unsigned s_defaultSampleCount = 8;
#else
// On embedded, we sacrifice a bit of antialiasing quality to save memory and improve
// performance.
static const unsigned s_defaultSampleCount = 4;
#endif
#else
// Disable MSAA by default.
static const unsigned s_defaultSampleCount = 0;
#endif

#if !(PLATFORM(PLAYSTATION) && USE(COORDINATED_GRAPHICS))
static void bb10ReportMissingGLFunctions(const GrGLInterface* interface)
{
    if (!interface)
        return;
    int missing = 0;
#define BB10_CHECK(name) do { if (!interface->fFunctions.name) ++missing; } while (0)
    BB10_CHECK(fActiveTexture);
    BB10_CHECK(fAttachShader);
    BB10_CHECK(fBeginQuery);
    BB10_CHECK(fBindAttribLocation);
    BB10_CHECK(fBindBuffer);
    BB10_CHECK(fBindFragDataLocation);
    BB10_CHECK(fBindFragDataLocationIndexed);
    BB10_CHECK(fBindFramebuffer);
    BB10_CHECK(fBindRenderbuffer);
    BB10_CHECK(fBindSampler);
    BB10_CHECK(fBindTexture);
    BB10_CHECK(fBindUniformLocation);
    BB10_CHECK(fBindVertexArray);
    BB10_CHECK(fBlendBarrier);
    BB10_CHECK(fBlendColor);
    BB10_CHECK(fBlendEquation);
    BB10_CHECK(fBlendFunc);
    BB10_CHECK(fBlitFramebuffer);
    BB10_CHECK(fBufferData);
    BB10_CHECK(fBufferSubData);
    BB10_CHECK(fCheckFramebufferStatus);
    BB10_CHECK(fClear);
    BB10_CHECK(fClearColor);
    BB10_CHECK(fClearStencil);
    BB10_CHECK(fClientWaitSync);
    BB10_CHECK(fColorMask);
    BB10_CHECK(fCompileShader);
    BB10_CHECK(fCompressedTexImage2D);
    BB10_CHECK(fCompressedTexSubImage2D);
    BB10_CHECK(fCopyBufferSubData);
    BB10_CHECK(fCopyTexSubImage2D);
    BB10_CHECK(fCreateProgram);
    BB10_CHECK(fCreateShader);
    BB10_CHECK(fCullFace);
    BB10_CHECK(fDebugMessageCallback);
    BB10_CHECK(fDebugMessageControl);
    BB10_CHECK(fDebugMessageInsert);
    BB10_CHECK(fDeleteBuffers);
    BB10_CHECK(fDeleteFences);
    BB10_CHECK(fDeleteFramebuffers);
    BB10_CHECK(fDeleteProgram);
    BB10_CHECK(fDeleteQueries);
    BB10_CHECK(fDeleteRenderbuffers);
    BB10_CHECK(fDeleteSamplers);
    BB10_CHECK(fDeleteShader);
    BB10_CHECK(fDeleteSync);
    BB10_CHECK(fDeleteTextures);
    BB10_CHECK(fDeleteVertexArrays);
    BB10_CHECK(fDepthMask);
    BB10_CHECK(fDisable);
    BB10_CHECK(fDisableVertexAttribArray);
    BB10_CHECK(fDiscardFramebuffer);
    BB10_CHECK(fDrawArrays);
    BB10_CHECK(fDrawArraysIndirect);
    BB10_CHECK(fDrawArraysInstanced);
    BB10_CHECK(fDrawArraysInstancedBaseInstance);
    BB10_CHECK(fDrawBuffer);
    BB10_CHECK(fDrawBuffers);
    BB10_CHECK(fDrawElements);
    BB10_CHECK(fDrawElementsIndirect);
    BB10_CHECK(fDrawElementsInstanced);
    BB10_CHECK(fDrawElementsInstancedBaseVertexBaseInstance);
    BB10_CHECK(fDrawRangeElements);
    BB10_CHECK(fEnable);
    BB10_CHECK(fEnableVertexAttribArray);
    BB10_CHECK(fEndQuery);
    BB10_CHECK(fFenceSync);
    BB10_CHECK(fFinish);
    BB10_CHECK(fFinishFence);
    BB10_CHECK(fFlush);
    BB10_CHECK(fFlushMappedBufferRange);
    BB10_CHECK(fFramebufferRenderbuffer);
    BB10_CHECK(fFramebufferTexture2D);
    BB10_CHECK(fFramebufferTexture2DMultisample);
    BB10_CHECK(fFrontFace);
    BB10_CHECK(fGenBuffers);
    BB10_CHECK(fGenFences);
    BB10_CHECK(fGenFramebuffers);
    BB10_CHECK(fGenQueries);
    BB10_CHECK(fGenRenderbuffers);
    BB10_CHECK(fGenSamplers);
    BB10_CHECK(fGenTextures);
    BB10_CHECK(fGenVertexArrays);
    BB10_CHECK(fGenerateMipmap);
    BB10_CHECK(fGetBufferParameteriv);
    BB10_CHECK(fGetDebugMessageLog);
    BB10_CHECK(fGetError);
    BB10_CHECK(fGetFloatv);
    BB10_CHECK(fGetFramebufferAttachmentParameteriv);
    BB10_CHECK(fGetIntegerv);
    BB10_CHECK(fGetInternalformativ);
    BB10_CHECK(fGetMultisamplefv);
    BB10_CHECK(fGetProgramBinary);
    BB10_CHECK(fGetProgramInfoLog);
    BB10_CHECK(fGetProgramiv);
    BB10_CHECK(fGetQueryObjecti64v);
    BB10_CHECK(fGetQueryObjectui64v);
    BB10_CHECK(fGetQueryObjectuiv);
    BB10_CHECK(fGetQueryiv);
    BB10_CHECK(fGetRenderbufferParameteriv);
    BB10_CHECK(fGetShaderInfoLog);
    BB10_CHECK(fGetShaderPrecisionFormat);
    BB10_CHECK(fGetShaderiv);
    BB10_CHECK(fGetString);
    BB10_CHECK(fGetStringi);
    BB10_CHECK(fGetTexLevelParameteriv);
    BB10_CHECK(fGetUniformLocation);
    BB10_CHECK(fInsertEventMarker);
    BB10_CHECK(fInvalidateBufferData);
    BB10_CHECK(fInvalidateBufferSubData);
    BB10_CHECK(fInvalidateFramebuffer);
    BB10_CHECK(fInvalidateSubFramebuffer);
    BB10_CHECK(fInvalidateTexImage);
    BB10_CHECK(fInvalidateTexSubImage);
    BB10_CHECK(fIsSync);
    BB10_CHECK(fIsTexture);
    BB10_CHECK(fLineWidth);
    BB10_CHECK(fLinkProgram);
    BB10_CHECK(fMapBuffer);
    BB10_CHECK(fMapBufferRange);
    BB10_CHECK(fMapBufferSubData);
    BB10_CHECK(fMapTexSubImage2D);
    BB10_CHECK(fMultiDrawArraysIndirect);
    BB10_CHECK(fMultiDrawArraysInstancedBaseInstance);
    BB10_CHECK(fMultiDrawElementsIndirect);
    BB10_CHECK(fMultiDrawElementsInstancedBaseVertexBaseInstance);
    BB10_CHECK(fObjectLabel);
    BB10_CHECK(fPatchParameteri);
    BB10_CHECK(fPixelStorei);
    BB10_CHECK(fPolygonMode);
    BB10_CHECK(fPopDebugGroup);
    BB10_CHECK(fPopGroupMarker);
    BB10_CHECK(fProgramBinary);
    BB10_CHECK(fProgramParameteri);
    BB10_CHECK(fPushDebugGroup);
    BB10_CHECK(fPushGroupMarker);
    BB10_CHECK(fQueryCounter);
    BB10_CHECK(fReadBuffer);
    BB10_CHECK(fReadPixels);
    BB10_CHECK(fRenderbufferStorage);
    BB10_CHECK(fRenderbufferStorageMultisample);
    BB10_CHECK(fRenderbufferStorageMultisampleES2APPLE);
    BB10_CHECK(fRenderbufferStorageMultisampleES2EXT);
    BB10_CHECK(fResolveMultisampleFramebuffer);
    BB10_CHECK(fSamplerParameterf);
    BB10_CHECK(fSamplerParameteri);
    BB10_CHECK(fSamplerParameteriv);
    BB10_CHECK(fScissor);
    BB10_CHECK(fSetFence);
    BB10_CHECK(fShaderSource);
    BB10_CHECK(fStencilFunc);
    BB10_CHECK(fStencilFuncSeparate);
    BB10_CHECK(fStencilMask);
    BB10_CHECK(fStencilMaskSeparate);
    BB10_CHECK(fStencilOp);
    BB10_CHECK(fStencilOpSeparate);
    BB10_CHECK(fTestFence);
    BB10_CHECK(fTexBuffer);
    BB10_CHECK(fTexBufferRange);
    BB10_CHECK(fTexImage2D);
    BB10_CHECK(fTexParameterf);
    BB10_CHECK(fTexParameterfv);
    BB10_CHECK(fTexParameteri);
    BB10_CHECK(fTexParameteriv);
    BB10_CHECK(fTexStorage2D);
    BB10_CHECK(fTexSubImage2D);
    BB10_CHECK(fTextureBarrier);
    BB10_CHECK(fUniform1f);
    BB10_CHECK(fUniform1fv);
    BB10_CHECK(fUniform1i);
    BB10_CHECK(fUniform1iv);
    BB10_CHECK(fUniform2f);
    BB10_CHECK(fUniform2fv);
    BB10_CHECK(fUniform2i);
    BB10_CHECK(fUniform2iv);
    BB10_CHECK(fUniform3f);
    BB10_CHECK(fUniform3fv);
    BB10_CHECK(fUniform3i);
    BB10_CHECK(fUniform3iv);
    BB10_CHECK(fUniform4f);
    BB10_CHECK(fUniform4fv);
    BB10_CHECK(fUniform4i);
    BB10_CHECK(fUniform4iv);
    BB10_CHECK(fUniformMatrix2fv);
    BB10_CHECK(fUniformMatrix3fv);
    BB10_CHECK(fUniformMatrix4fv);
    BB10_CHECK(fUnmapBuffer);
    BB10_CHECK(fUnmapBufferSubData);
    BB10_CHECK(fUnmapTexSubImage2D);
    BB10_CHECK(fUseProgram);
    BB10_CHECK(fVertexAttrib1f);
    BB10_CHECK(fVertexAttrib2fv);
    BB10_CHECK(fVertexAttrib3fv);
    BB10_CHECK(fVertexAttrib4fv);
    BB10_CHECK(fVertexAttribDivisor);
    BB10_CHECK(fVertexAttribIPointer);
    BB10_CHECK(fVertexAttribPointer);
    BB10_CHECK(fViewport);
    BB10_CHECK(fWaitSync);
    BB10_CHECK(fWindowRectangles);
#undef BB10_CHECK
}

#if OS(QNX)
static GrGLFuncPtr bb10GetGLProc(void*, const char name[])
{
    auto proc = reinterpret_cast<GrGLFuncPtr>(eglGetProcAddress(name));
    if (!proc)
        proc = reinterpret_cast<GrGLFuncPtr>(dlsym(RTLD_DEFAULT, name));
    return proc;
}
#endif

static sk_sp<const GrGLInterface> skiaGLInterface()
{
    static NeverDestroyed<sk_sp<const GrGLInterface>> grGLInterface {
        [] -> sk_sp<const GrGLInterface> {
#if OS(QNX)
            auto interface = GrGLMakeAssembledGLESInterface(nullptr, bb10GetGLProc);
#elif USE(LIBEPOXY)
            auto interface = GrGLInterfaces::MakeEpoxyEGL();
#else
            auto interface = GrGLInterfaces::MakeEGL();
#endif
            if (interface && !interface->validate())
                bb10ReportMissingGLFunctions(interface.get());
            return interface;
        }()
    };

    return grGLInterface.get();
}

static thread_local RefPtr<SkiaGLContext> s_skiaGLContext;

#if USE(LIBDRM)
static inline bool isNewIntelDevice()
{
    auto eglDisplay = eglGetCurrentDisplay();
    if (eglDisplay == EGL_NO_DISPLAY)
        return false;

    if (!GLContext::isExtensionSupported(eglQueryString(nullptr, EGL_EXTENSIONS), "EGL_EXT_device_query"))
        return false;

    EGLDeviceEXT eglDevice;
    if (!eglQueryDisplayAttribEXT(eglDisplay, EGL_DEVICE_EXT, reinterpret_cast<EGLAttrib*>(&eglDevice)))
        return false;

    if (!GLContext::isExtensionSupported(eglQueryDeviceStringEXT(eglDevice, EGL_EXTENSIONS), "EGL_EXT_device_drm"))
        return false;

    const char* device = eglQueryDeviceStringEXT(eglDevice, EGL_DRM_DEVICE_FILE_EXT);
    if (!device || !*device)
        return false;

    auto fd = UnixFileDescriptor { open(device, O_RDWR | O_CLOEXEC), UnixFileDescriptor::Adopt };
    if (!fd)
        return false;

    drmDevicePtr drmDevice;
    if (drmGetDevice2(fd.value(), 0, &drmDevice))
        return false;

    if (drmDevice->bustype != DRM_BUS_PCI) {
        drmFreeDevice(&drmDevice);
        return false;
    }

    auto vendorID = drmDevice->deviceinfo.pci->vendor_id;
    auto deviceID = drmDevice->deviceinfo.pci->device_id;
    drmFreeDevice(&drmDevice);

    static constexpr uint32_t intelVendorID = 0x8086;
    if (vendorID != intelVendorID)
        return false;

    // On pre-Ice Lake Intel GPUs MSAA performance is not acceptable.
    uint32_t maskedDeviceID = deviceID & 0xFF00;
    switch (maskedDeviceID) {
    case 0x2900: // Broadwater
    case 0x2A00: // Broadwater or Eaglelake
    case 0x2E00: // Eaglelake
    case 0x0000: // Ironlake
    case 0x0100: // Ivybridge, Baytrail or Sandybridge
    case 0x0F00: // Baytrail
    case 0x0A00: // Apollolake or Haswell
    case 0x0400: // Haswell
    case 0x0C00: // Haswell
    case 0x0D00: // Haswell
    case 0x2200: // Cherrytrail
    case 0x1600: // Broadwell
    case 0x5A00: // Apollolake or Cannonlake
    case 0x1900: // Skylake
    case 0x1A00: // Apollolake
    case 0x3100: // Geminilake
    case 0x5900: // Amberlake or Kabylake
    case 0x8700: // Kabylake or Coffeelake
    case 0x3E00: // Whiskeylake or Coffeelake
    case 0x9B00: // Cometlake
        return false;
    case 0x8A00: // Icelake
    case 0x4500: // Elkhartlake
    case 0x4E00: // Jasperlake
    case 0x9A00: // Tigerlake
    case 0x4c00: // Rocketlake
    case 0x4900: // DG1
    case 0x4600: // Alderlake
    case 0x4F00: // Alchemist
    case 0x5600: // Alchemist
    case 0xA700: // Raptorlake
    case 0x7D00: // Arrowlake or Meteorlake
    case 0xB600: // Arrowlake or Meteorlake
    case 0x6400: // Lunarlake
    case 0xE200: // Battlemage
    case 0xB000: // Pantherlake
        return true;
    default:
        break;
    }

    return false;
}
#endif

static bool shouldAllowMSAAOnNewIntel()
{
#if USE(LIBDRM)
    static std::once_flag onceFlag;
    static bool allowMSAAOnNewIntel;
    std::call_once(onceFlag, [] {
        allowMSAAOnNewIntel = isNewIntelDevice();
    });
    return allowMSAAOnNewIntel;
#else
    return false;
#endif
}

static unsigned initializeMSAASampleCount(GrDirectContext* grContext)
{
    static std::once_flag onceFlag;
    static int sampleCount = s_defaultSampleCount;

    std::call_once(onceFlag, [grContext] {
        // Let the user override the default sample count if they want to.
        String envString = String::fromLatin1(getenv("WEBKIT_SKIA_MSAA_SAMPLE_COUNT"));
        if (!envString.isEmpty())
            sampleCount = parseInteger<unsigned>(envString).value_or(0);

        if (sampleCount <= 1) {
            // Values of 0 or 1 mean disabling MSAA.
            sampleCount = 0;
            return;
        }

        // Skia checks internally whether MSAA is supported, but also disables it for several platforms where it
        // knows there are bugs. The only way to know whether our sample count will work is trying to create a
        // surface with that value and check whether it works.
        auto imageInfo = SkImageInfo::Make(512, 512, kRGBA_8888_SkColorType, kPremul_SkAlphaType, SkColorSpace::MakeSRGB());
        SkSurfaceProps properties = FontRenderOptions::singleton().createSurfaceProps();
        auto surface = SkSurfaces::RenderTarget(grContext, skgpu::Budgeted::kNo, imageInfo, sampleCount, kTopLeft_GrSurfaceOrigin, &properties);

        // If the creation of the surface failed, disable MSAA.
        if (!surface)
            sampleCount = 0;
    });

    return sampleCount;
}

static constexpr size_t s_lowEndDeviceMemoryThresholdBytes = 2 * GB;
static constexpr size_t s_highEndDeviceMemoryThresholdBytes = 4 * GB;

static constexpr size_t s_lowEndDeviceGlyphCacheTextureMaximumBytes = 2 * MB;
static constexpr size_t s_lowEndMaxResourceCacheBytes = 48 * MB;
static constexpr size_t s_maxResourceCacheBytes = 80 * MB;

static std::optional<size_t> glyphCacheTextureMaximumBytes()
{
    size_t memorySize = WTF::ramSize();
    if (memorySize < s_lowEndDeviceMemoryThresholdBytes)
        return s_lowEndDeviceGlyphCacheTextureMaximumBytes;
    return std::nullopt;
}

static size_t initializeMaxResourceCacheBytes(GrDirectContext* grContext)
{
    size_t memorySize = WTF::ramSize();
    if (memorySize < s_lowEndDeviceMemoryThresholdBytes)
        grContext->setResourceCacheLimit(s_lowEndMaxResourceCacheBytes);
    else if (memorySize < s_highEndDeviceMemoryThresholdBytes)
        grContext->setResourceCacheLimit(s_maxResourceCacheBytes);
    // Use GrDirectContext default (256MB) for high end devices.
    return grContext->getResourceCacheLimit();
}

class SkiaGLContext : public ThreadSafeRefCountedAndCanMakeThreadSafeWeakPtr<SkiaGLContext> {
public:
    static Ref<SkiaGLContext> create(PlatformDisplay& display)
    {
        return adoptRef(*new SkiaGLContext(display));
    }

    static Ref<SkiaGLContext> create(std::unique_ptr<GLContext>&& glContext)
    {
        return adoptRef(*new SkiaGLContext(WTF::move(glContext)));
    }

    ~SkiaGLContext()
    {
        auto glContext = WTF::move(m_skiaGLContext);
        auto grContext = WTF::move(m_skiaGrContext);
        if (!glContext)
            return;

        // The context of a thread is destroyed when the thread exits, which can happen while the main thread
        // terminates the display. Once it is terminated, drop the Skia resources without calling into GL.
        RefPtr display = glContext->display();
        bool didRelease = display && display->runIfNotTerminated([&](EGLDisplay) {
            glContext->makeContextCurrent();
            grContext->releaseResourcesAndAbandonContext();
            grContext = nullptr;
        });
        if (!didRelease)
            grContext->abandonContext();
    }

    GLContext* skiaGLContext() const
    {
        Locker locker { m_lock };
        return m_skiaGLContext.get();
    }

    GrDirectContext* skiaGrContext() const
    {
        Locker locker { m_lock };
        return m_skiaGrContext.get();
    }

    unsigned sampleCount() const
    {
        return m_sampleCount;
    }

    size_t maxResourceCacheBytes() const
    {
        return m_maxResourceCacheBytes;
    }

    void releaseUnusedResources(WTF::Critical critical)
    {
        Locker locker { m_lock };
        if (!m_skiaGLContext)
            return;

        GLContext::ScopedGLContextCurrent scopedCurrent(*m_skiaGLContext);
        switch (critical) {
        case Critical::No:
            m_skiaGrContext->purgeUnlockedResources(GrPurgeResourceOptions::kScratchResourcesOnly);
            break;
        case Critical::Yes:
            m_skiaGrContext->freeGpuResources();
            break;
        }
    }

private:
    explicit SkiaGLContext(PlatformDisplay& display)
        : SkiaGLContext(GLContext::createOffscreen(display))
    {
    }

    explicit SkiaGLContext(std::unique_ptr<GLContext>&& glContext)
    {
#if OS(QNX)
        {
            dlopen("libGLESv2.so.1", RTLD_NOW | RTLD_GLOBAL);
            dlopen("libGLESv2.so.2", RTLD_NOW | RTLD_GLOBAL);
        }
#endif
        if (!glContext)
            return;
        if (!glContext->makeContextCurrent())
            return;

        // FIXME: Add shader cache.
        GrContextOptions options;
        options.fAllowMSAAOnNewIntel = shouldAllowMSAAOnNewIntel();
        // Skia defaults this to true, which alters the texture2D() calls in all generated shaders,
        // applying a so-called negative LOD bias, forcing texture2D() sampling into a LOD-computing
        // lookup which is a slow-path in certain tiled GPUs (such as Vivante/etnaviv). Since we
        // don't use any mipmapping, it's safe to disable that, and avoid performance hits.
        options.fSharpenMipmappedTextures = false;
        thread_local std::unique_ptr<SkExecutor> s_executor = SkExecutor::MakeFIFOThreadPool(2);
        options.fExecutor = s_executor.get();
        if (auto bytes = glyphCacheTextureMaximumBytes())
            options.fGlyphCacheTextureMaximumBytes = *bytes;

        auto interface = skiaGLInterface();
        auto grContext = GrDirectContexts::MakeGL(WTF::move(interface), options);
        if (!grContext)
            WTFLogAlways("SkiaGLContext: could not create a GrDirectContext");
        if (grContext) {
            m_skiaGLContext = WTF::move(glContext);
            m_skiaGrContext = WTF::move(grContext);
            m_sampleCount = initializeMSAASampleCount(m_skiaGrContext.get());
            m_maxResourceCacheBytes = initializeMaxResourceCacheBytes(m_skiaGrContext.get());
        }
    }

    std::unique_ptr<GLContext> m_skiaGLContext WTF_GUARDED_BY_LOCK(m_lock);
    sk_sp<GrDirectContext> m_skiaGrContext WTF_GUARDED_BY_LOCK(m_lock);
    mutable Lock m_lock;
    unsigned m_sampleCount { 0 };
    size_t m_maxResourceCacheBytes { 0 };
};
#endif

GLContext* PlatformDisplay::skiaGLContext()
{
#if PLATFORM(GTK) || PLATFORM(WPE) || (PLATFORM(PLAYSTATION) && !USE(COORDINATED_GRAPHICS))
    if (!s_skiaGLContext) {
        s_skiaGLContext = SkiaGLContext::create(*this);
        m_skiaGLContexts.add(*s_skiaGLContext);
    }
    return s_skiaGLContext->skiaGLContext();
#else
    // The PlayStation OpenGL implementation does not dispatch to the context bound to
    // the current thread so Skia cannot use OpenGL with coordinated graphics.
    return nullptr;
#endif
}

void PlatformDisplay::makeSkiaGLContextCurrentIfExists()
{
#if PLATFORM(WIN)
    auto* display = &sharedDisplay();
#else
    auto* display = sharedDisplayIfExists();
    if (!display)
        return;
#endif
    if (auto* glContext = display->skiaGLContext())
        glContext->makeContextCurrent();
}

void PlatformDisplay::setSkiaGLContextForCurrentThread(std::unique_ptr<GLContext>&& glContext)
{
    if (!glContext) {
        clearSkiaGLContext();
        return;
    }
    ASSERT(!s_skiaGLContext);
    s_skiaGLContext = SkiaGLContext::create(WTF::move(glContext));
    m_skiaGLContexts.add(*s_skiaGLContext);
}

GrDirectContext* PlatformDisplay::skiaGrContext() const
{
    RELEASE_ASSERT(s_skiaGLContext);
    return s_skiaGLContext->skiaGrContext();
}

unsigned PlatformDisplay::msaaSampleCount() const
{
    return s_skiaGLContext ? s_skiaGLContext->sampleCount() : 0;
}

size_t PlatformDisplay::maxSkiaResourceCacheBytes() const
{
    return s_skiaGLContext ? s_skiaGLContext->maxResourceCacheBytes() : 0;
}

void PlatformDisplay::skiaReleaseUnusedResources(WTF::Critical critical)
{
    if (s_skiaGLContext)
        s_skiaGLContext->releaseUnusedResources(critical);
}

void PlatformDisplay::clearSkiaGLContext()
{
    s_skiaGLContext = nullptr;
}

} // namespace WebCore

#endif // USE(SKIA)
