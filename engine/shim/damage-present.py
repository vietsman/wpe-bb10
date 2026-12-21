from pathlib import Path

base = Path("/cache/src/wpewebkit-dfg/Source/WebKit/WebProcess/WebPage/CoordinatedGraphics")

# ---- header ----
p = base / "AcceleratedSurface.h"
s = p.read_text()
old = """        void willRenderFrame() override;
        void didRenderFrame() override;
        static gboolean updateGeometryCallback(gpointer);
"""
new = """        void willRenderFrame() override;
        void didRenderFrame() override;
        void sendFrame(Vector<WebCore::IntRect, 1>&&) override;
        static gboolean updateGeometryCallback(gpointer);
"""
assert old in s
s = s.replace(old, new, 1)
old = """        guint m_geometryTimer { 0 };
        int m_appliedGeometry[5] { -1, -1, -1, -1, -1 };
"""
new = """        guint m_geometryTimer { 0 };
        int m_appliedGeometry[5] { -1, -1, -1, -1, -1 };
        void* m_postSubBuffer { nullptr };
"""
assert old in s
s = s.replace(old, new, 1)
p.write_text(s)

# ---- implementation ----
p = base / "AcceleratedSurface.cpp"
s = p.read_text()

old = """void AcceleratedSurface::RenderTargetDirectBB10::didRenderFrame()
{
    if (m_display && m_surface)
        eglSwapBuffers((EGLDisplay)m_display, (EGLSurface)m_surface);
}
"""
new = """void AcceleratedSurface::RenderTargetDirectBB10::didRenderFrame()
{
    // Presentation happens in sendFrame(), where the damage rectangles are
    // known.
}

void AcceleratedSurface::RenderTargetDirectBB10::sendFrame(Vector<WebCore::IntRect, 1>&& damageRects)
{
    if (!m_display || !m_surface)
        return;
    if (!m_postSubBuffer)
        m_postSubBuffer = (void*)eglGetProcAddress("eglPostSubBufferNV");

#if ENABLE(DAMAGE_TRACKING)
    if (damageRects.isEmpty())
        return;
#endif

    if (m_postSubBuffer && !damageRects.isEmpty()) {
        WebCore::IntRect damage = damageRects[0];
        for (size_t i = 1; i < damageRects.size(); ++i)
            damage.unite(damageRects[i]);
        typedef unsigned EGLBoolean;
        typedef EGLBoolean (*PostSubBufferFn)(EGLDisplay, EGLSurface, EGLint, EGLint, EGLint, EGLint);
        auto post = (PostSubBufferFn)m_postSubBuffer;
        if (post((EGLDisplay)m_display, (EGLSurface)m_surface,
                damage.x(), damage.y(), damage.width(), damage.height()))
            return;
    }
    eglSwapBuffers((EGLDisplay)m_display, (EGLSurface)m_surface);
}
"""
assert old in s
s = s.replace(old, new, 1)
p.write_text(s)
print("damage-aware direct presentation added")
