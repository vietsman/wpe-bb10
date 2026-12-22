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
#include "WPEDisplayBB10.h"

#include <stdio.h>

#include <dlfcn.h>
#include <epoxy/egl.h>

#include "WPEDisplayBB10Private.h"
#include "WPEEGLError.h"
#include "WPEExtensions.h"
#include "WPEScreenBB10.h"
#include "WPEToplevelBB10.h"
#include "WPEViewBB10.h"
#include <stdlib.h>
#include <string.h>
#include <wtf/glib/GRefPtr.h>
#include <wtf/glib/WTFGType.h>
#include <wtf/text/CString.h>

struct _WPEDisplayBB10Private {
    screen_context_t context { nullptr };
    screen_display_t screenDisplay { nullptr };
    int width { 0 };
    int height { 0 };
    int physicalWidth { 0 };
    int physicalHeight { 0 };
    CString groupName;
    CString windowId;
    GRefPtr<WPEScreen> screen;
};

WEBKIT_DEFINE_FINAL_TYPE_WITH_CODE(WPEDisplayBB10, wpe_display_bb10, WPE_TYPE_DISPLAY, WPEDisplay,
    wpeEnsureExtensionPointsRegistered();
    g_io_extension_point_implement(WPE_DISPLAY_EXTENSION_POINT_NAME, g_define_type_id, "bb10", 0))

static void wpeDisplayBB10Constructed(GObject* object)
{
    G_OBJECT_CLASS(wpe_display_bb10_parent_class)->constructed(object);

    auto* priv = WPE_DISPLAY_BB10(object)->priv;
    int width = 720;
    int height = 720;
    if (const char* value = g_getenv("BB10_SCREEN_WIDTH"))
        width = atoi(value);
    if (const char* value = g_getenv("BB10_SCREEN_HEIGHT"))
        height = atoi(value);
    if (width <= 0)
        width = 720;
    if (height <= 0)
        height = 720;
    priv->width = width;
    priv->height = height;

    priv->screen = adoptGRef(WPE_SCREEN(g_object_new(WPE_TYPE_SCREEN_BB10, "id", static_cast<guint>(1), nullptr)));
    wpe_screen_set_position(priv->screen.get(), 0, 0);
    wpe_screen_set_size(priv->screen.get(), width, height);
    wpe_screen_set_physical_size(priv->screen.get(), 60, 60);
    wpe_screen_set_refresh_rate(priv->screen.get(), 60000);
}

static void wpeDisplayBB10Dispose(GObject* object)
{
    auto* priv = WPE_DISPLAY_BB10(object)->priv;
    priv->screen = nullptr;
    if (priv->context) {
        screen_destroy_context(priv->context);
        priv->context = nullptr;
    }
    G_OBJECT_CLASS(wpe_display_bb10_parent_class)->dispose(object);
}

static gboolean wpeDisplayBB10Connect(WPEDisplay* display, GError** error)
{
    auto* priv = WPE_DISPLAY_BB10(display)->priv;
    if (priv->context)
        return TRUE;

    if (screen_create_context(&priv->context, SCREEN_APPLICATION_CONTEXT) != 0) {
        g_set_error_literal(error, WPE_DISPLAY_ERROR, WPE_DISPLAY_ERROR_CONNECTION_FAILED,
            "Failed to create the Screen context");
        priv->context = nullptr;
        return FALSE;
    }

    int displayCount = 0;
    screen_get_context_property_iv(priv->context, SCREEN_PROPERTY_DISPLAY_COUNT, &displayCount);
    if (displayCount <= 0) {
        g_set_error_literal(error, WPE_DISPLAY_ERROR, WPE_DISPLAY_ERROR_CONNECTION_FAILED,
            "Screen reported no displays");
        screen_destroy_context(priv->context);
        priv->context = nullptr;
        return FALSE;
    }

    g_autofree screen_display_t* displays = g_new0(screen_display_t, displayCount);
    screen_get_context_property_pv(priv->context, SCREEN_PROPERTY_DISPLAYS, reinterpret_cast<void**>(displays));
    priv->screenDisplay = displays[0];

    int size[2] = { 0, 0 };
    screen_get_display_property_iv(priv->screenDisplay, SCREEN_PROPERTY_SIZE, size);
    priv->width = size[0];
    priv->height = size[1];

    int physicalSize[2] = { 0, 0 };
    screen_get_display_property_iv(priv->screenDisplay, SCREEN_PROPERTY_PHYSICAL_SIZE, physicalSize);
    priv->physicalWidth = physicalSize[0];
    priv->physicalHeight = physicalSize[1];

    if (priv->width > 0 && priv->height > 0)
        wpe_screen_set_size(priv->screen.get(), priv->width, priv->height);
    wpe_screen_set_physical_size(priv->screen.get(),
        priv->physicalWidth > 0 ? priv->physicalWidth : 60,
        priv->physicalHeight > 0 ? priv->physicalHeight : 60);

    return TRUE;
}

static WPEView* wpeDisplayBB10CreateView(WPEDisplay* display)
{
    return WPE_VIEW(g_object_new(WPE_TYPE_VIEW_BB10, "display", display, nullptr));
}

static WPEToplevel* wpeDisplayBB10CreateToplevel(WPEDisplay* display, guint)
{
    return WPE_TOPLEVEL(g_object_new(WPE_TYPE_TOPLEVEL_BB10, "display", display, nullptr));
}

static gpointer wpeDisplayBB10GetEGLDisplay(WPEDisplay*, GError** error)
{
    /* The Adreno GLESv2 driver resolves symbols from libEGL; epoxy loads
     * libEGL with RTLD_LOCAL, so make it global before EGL initializes. */
    dlopen("libEGL.so.1", RTLD_NOW | RTLD_GLOBAL);

    EGLDisplay display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (display == EGL_NO_DISPLAY) {
        g_set_error_literal(error, WPE_EGL_ERROR, WPE_EGL_ERROR_NOT_AVAILABLE,
            "Failed to get the BB10 EGL display (is GRAPHICS_ROOT set?)");
        return nullptr;
    }
    return display;
}

static guint wpeDisplayBB10GetNScreens(WPEDisplay* display)
{
    if (g_getenv("BB10_NO_SCREEN"))
        return 0;
    return WPE_DISPLAY_BB10(display)->priv->screen ? 1 : 0;
}

static WPEScreen* wpeDisplayBB10GetScreen(WPEDisplay* display, guint index)
{
    if (index || g_getenv("BB10_NO_SCREEN"))
        return nullptr;
    return WPE_DISPLAY_BB10(display)->priv->screen.get();
}


static WPEBufferFormats* wpeDisplayBB10GetPreferredBufferFormats(WPEDisplay*)
{
    static GRefPtr<WPEBufferFormats> formats;
    if (!formats) {
        // Shared-memory rendering formats matching the Screen RGBX/RGBA buffers.
        constexpr guint32 argb8888 = 0x34325241; // DRM_FORMAT_ARGB8888
        constexpr guint32 xrgb8888 = 0x34325258; // DRM_FORMAT_XRGB8888
        constexpr guint64 noModifier = 0x00ffffffffffffff; // DRM_FORMAT_MOD_INVALID
        auto* builder = wpe_buffer_formats_builder_new(nullptr);
        wpe_buffer_formats_builder_append_group(builder, nullptr, WPE_BUFFER_FORMAT_USAGE_RENDERING);
        wpe_buffer_formats_builder_append_format(builder, argb8888, noModifier);
        wpe_buffer_formats_builder_append_format(builder, xrgb8888, noModifier);
        formats = adoptGRef(wpe_buffer_formats_builder_end(builder));
    }
    return formats.get();
}

static gboolean wpeDisplayBB10UseExplicitSync(WPEDisplay*)
{
    return FALSE;
}
static void wpe_display_bb10_class_init(WPEDisplayBB10Class* displayClass)
{
    GObjectClass* objectClass = G_OBJECT_CLASS(displayClass);
    objectClass->constructed = wpeDisplayBB10Constructed;
    objectClass->dispose = wpeDisplayBB10Dispose;

    WPEDisplayClass* parentClass = WPE_DISPLAY_CLASS(displayClass);
    parentClass->connect = wpeDisplayBB10Connect;
    parentClass->create_view = wpeDisplayBB10CreateView;
    parentClass->create_toplevel = wpeDisplayBB10CreateToplevel;
    parentClass->get_egl_display = wpeDisplayBB10GetEGLDisplay;
    parentClass->get_preferred_buffer_formats = wpeDisplayBB10GetPreferredBufferFormats;
    parentClass->get_n_screens = wpeDisplayBB10GetNScreens;
    parentClass->get_screen = wpeDisplayBB10GetScreen;
    parentClass->use_explicit_sync = wpeDisplayBB10UseExplicitSync;
}

WPEDisplay* wpe_display_bb10_new(const char* groupName, const char* windowId, GError** error)
{
    if (error)
        *error = nullptr;

    auto* display = WPE_DISPLAY_BB10(g_object_new(WPE_TYPE_DISPLAY_BB10, nullptr));
    auto* priv = display->priv;
    if (groupName && *groupName)
        priv->groupName = CString(groupName);
    if (windowId && *windowId)
        priv->windowId = CString(windowId);
    return WPE_DISPLAY(display);
}

gboolean wpeDisplayBB10EnsureConnected(WPEDisplay* display)
{
    GError* error = nullptr;
    if (wpe_display_connect(display, &error))
        return TRUE;
    g_warning("WPEDisplayBB10: %s", error ? error->message : "failed to connect");
    g_clear_error(&error);
    return FALSE;
}

screen_context_t wpeDisplayBB10GetContext(WPEDisplay* display)
{
    return WPE_DISPLAY_BB10(display)->priv->context;
}

const char* wpeDisplayBB10GetGroupName(WPEDisplay* display)
{
    return WPE_DISPLAY_BB10(display)->priv->groupName.data();
}

const char* wpeDisplayBB10GetWindowId(WPEDisplay* display)
{
    return WPE_DISPLAY_BB10(display)->priv->windowId.data();
}

int wpeDisplayBB10GetWidth(WPEDisplay* display)
{
    return WPE_DISPLAY_BB10(display)->priv->width;
}

int wpeDisplayBB10GetHeight(WPEDisplay* display)
{
    return WPE_DISPLAY_BB10(display)->priv->height;
}

gpointer wpe_display_bb10_get_context(WPEDisplay* display)
{
    auto* priv = WPE_DISPLAY_BB10(display)->priv;
    if (!wpeDisplayBB10EnsureConnected(display))
        return nullptr;
    return priv->context;
}

gboolean wpe_display_bb10_capture_display(WPEDisplay* display, const char* path)
{
    auto* priv = WPE_DISPLAY_BB10(display)->priv;
    if (!path || !wpeDisplayBB10EnsureConnected(display))
        return FALSE;
    if (!priv->screenDisplay || !priv->context || priv->width <= 0 || priv->height <= 0)
        return FALSE;

    screen_pixmap_t pixmap = nullptr;
    if (screen_create_pixmap(&pixmap, priv->context) != 0)
        return FALSE;

    int format = SCREEN_FORMAT_RGBA8888;
    int size[2] = { priv->width, priv->height };
    int usage = SCREEN_USAGE_READ | SCREEN_USAGE_WRITE;
    screen_set_pixmap_property_iv(pixmap, SCREEN_PROPERTY_FORMAT, &format);
    screen_set_pixmap_property_iv(pixmap, SCREEN_PROPERTY_SIZE, size);
    screen_set_pixmap_property_iv(pixmap, SCREEN_PROPERTY_USAGE, &usage);
    if (screen_create_pixmap_buffer(pixmap) != 0) {
        screen_destroy_pixmap(pixmap);
        return FALSE;
    }

    screen_buffer_t buffer = nullptr;
    screen_get_pixmap_property_pv(pixmap, SCREEN_PROPERTY_RENDER_BUFFERS, reinterpret_cast<void**>(&buffer));
    void* data = nullptr;
    int stride = 0;
    screen_get_buffer_property_pv(buffer, SCREEN_PROPERTY_POINTER, &data);
    screen_get_buffer_property_iv(buffer, SCREEN_PROPERTY_STRIDE, &stride);

    int rect[4] = { 0, 0, priv->width, priv->height };
    gboolean ok = data && stride > 0
        && screen_read_display(priv->screenDisplay, buffer, 1, rect, 0) == 0;

    if (ok) {
        FILE* file = fopen(path, "wb");
        if (file) {
            fprintf(file, "P6\n%d %d\n255\n", priv->width, priv->height);
            const auto* source = static_cast<const unsigned char*>(data);
            for (int y = 0; y < priv->height; ++y) {
                const unsigned char* row = source + static_cast<size_t>(y) * stride;
                for (int x = 0; x < priv->width; ++x) {
                    unsigned char pixel[3] = { row[x * 4 + 2], row[x * 4 + 1], row[x * 4 + 0] };
                    fwrite(pixel, 1, 3, file);
                }
            }
            fclose(file);
        } else {
            ok = FALSE;
        }
    }

    screen_destroy_pixmap(pixmap);
    return ok;
}
