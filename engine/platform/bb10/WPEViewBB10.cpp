/*
 * Copyright (C) 2026 Browser10 project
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
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "config.h"
#include "WPEViewBB10.h"

#include "WPEToplevelBB10.h"
#include <wtf/glib/GRefPtr.h>
#include <wtf/glib/RunLoopSourcePriority.h>
#include <wtf/glib/WTFGType.h>

struct _WPEViewBB10Private {
    GRefPtr<GSource> focusSource;
    GRefPtr<GSource> frameSource;
    GRefPtr<WPEBuffer> pendingBuffer;
    GRefPtr<WPEBuffer> committedBuffer;
};

WEBKIT_DEFINE_FINAL_TYPE(WPEViewBB10, wpe_view_bb10, WPE_TYPE_VIEW, WPEView)

static gboolean wpeViewBB10FrameReady(gpointer userData)
{
    auto* view = WPE_VIEW(userData);
    auto* priv = WPE_VIEW_BB10(view)->priv;
    // GIdleSource is always ready regardless of ready_time, so it must remove
    // itself after running; it is recreated when the next frame is rendered.
    priv->frameSource = nullptr;
    if (priv->committedBuffer)
        wpe_view_buffer_released(view, priv->committedBuffer.get());
    priv->committedBuffer = WTF::move(priv->pendingBuffer);
    if (priv->committedBuffer)
        wpe_view_buffer_rendered(view, priv->committedBuffer.get());
    return G_SOURCE_REMOVE;
}

static void wpeViewBB10ScheduleFrame(WPEView* view)
{
    auto* priv = WPE_VIEW_BB10(view)->priv;
    if (priv->frameSource)
        return;
    priv->frameSource = adoptGRef(g_idle_source_new());
    g_source_set_priority(priv->frameSource.get(), RunLoopSourcePriority::RunLoopDispatcher);
    g_source_set_name(priv->frameSource.get(), "WPE bb10 frame");
    g_source_set_callback(priv->frameSource.get(), wpeViewBB10FrameReady, view, nullptr);
    g_source_attach(priv->frameSource.get(), g_main_context_get_thread_default());
}

static void wpeViewBB10Constructed(GObject* object)
{
    G_OBJECT_CLASS(wpe_view_bb10_parent_class)->constructed(object);

    auto* view = WPE_VIEW(object);
    auto* priv = WPE_VIEW_BB10(view)->priv;

    g_signal_connect(view, "notify::toplevel", G_CALLBACK(+[](WPEView* view, GParamSpec*, gpointer) {
        auto* priv = WPE_VIEW_BB10(view)->priv;
        auto* toplevel = wpe_view_get_toplevel(view);
        if (!toplevel) {
            if (priv->focusSource) {
                g_source_destroy(priv->focusSource.get());
                priv->focusSource = nullptr;
            }
            if (priv->frameSource) {
                g_source_destroy(priv->frameSource.get());
                priv->frameSource = nullptr;
            }
            if (priv->pendingBuffer)
                wpe_view_buffer_released(view, priv->pendingBuffer.get());
            if (priv->committedBuffer)
                wpe_view_buffer_released(view, priv->committedBuffer.get());
            priv->pendingBuffer = nullptr;
            priv->committedBuffer = nullptr;
            wpe_view_focus_out(view);
            wpe_view_unmap(view);
            return;
        }

        int width;
        int height;
        wpe_toplevel_get_size(toplevel, &width, &height);
        if (width && height)
            wpe_view_resized(view, width, height);
        wpe_view_map(view);

        if (priv->focusSource)
            return;

        priv->focusSource = adoptGRef(g_idle_source_new());
        g_source_set_priority(priv->focusSource.get(), RunLoopSourcePriority::RunLoopDispatcher);
        g_source_set_name(priv->focusSource.get(), "WPE bb10 view focus");
        g_source_set_callback(priv->focusSource.get(), [](gpointer userData) -> gboolean {
            auto* view = WPE_VIEW(userData);
            WPE_VIEW_BB10(view)->priv->focusSource = nullptr;
            if (wpe_view_get_mapped(view))
                wpe_view_focus_in(view);
            return G_SOURCE_REMOVE;
        }, view, nullptr);
        g_source_attach(priv->focusSource.get(), g_main_context_get_thread_default());
    }), nullptr);
}

static void wpeViewBB10Dispose(GObject* object)
{
    auto* priv = WPE_VIEW_BB10(object)->priv;
    if (priv->frameSource) {
        g_source_destroy(priv->frameSource.get());
        priv->frameSource = nullptr;
    }
    if (priv->committedBuffer) {
        wpe_view_buffer_released(WPE_VIEW(object), priv->committedBuffer.get());
        priv->committedBuffer = nullptr;
    }
    if (priv->focusSource) {
        g_source_destroy(priv->focusSource.get());
        priv->focusSource = nullptr;
    }
    G_OBJECT_CLASS(wpe_view_bb10_parent_class)->dispose(object);
}

static gboolean wpeViewBB10RenderBuffer(WPEView* view, WPEBuffer* buffer, const WPERectangle* damageRects,
    guint nDamageRects, GError** error)
{
    if (!WPE_IS_BUFFER_SHM(buffer)) {
        g_set_error_literal(error, WPE_VIEW_ERROR, WPE_VIEW_ERROR_RENDER_FAILED,
            "The BB10 Screen backend only supports WPEBufferSHM");
        return FALSE;
    }

    if (auto* toplevel = wpe_view_get_toplevel(view)) {
        if (WPE_IS_TOPLEVEL_BB10(toplevel))
            wpe_toplevel_bb10_render_buffer(toplevel, WPE_BUFFER_SHM(buffer), damageRects, nDamageRects);
    }

    auto* priv = WPE_VIEW_BB10(view)->priv;
    priv->pendingBuffer = buffer;
    wpeViewBB10ScheduleFrame(view);
    return TRUE;
}

static void wpe_view_bb10_class_init(WPEViewBB10Class* viewClass)
{
    GObjectClass* objectClass = G_OBJECT_CLASS(viewClass);
    objectClass->constructed = wpeViewBB10Constructed;
    objectClass->dispose = wpeViewBB10Dispose;

    WPEViewClass* parentClass = WPE_VIEW_CLASS(viewClass);
    parentClass->render_buffer = wpeViewBB10RenderBuffer;
}
