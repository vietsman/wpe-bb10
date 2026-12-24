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
#include "WPEToplevelBB10.h"

#include "WPEDisplayBB10Private.h"
#include "WPEViewBB10.h"
#include <algorithm>
#include <glib.h>
#include <stdio.h>
#include <string.h>
#include <wtf/glib/WTFGType.h>
#include <wtf/text/CString.h>

struct _WPEToplevelBB10Private {
    screen_context_t context { nullptr };
    screen_window_t window { nullptr };
    screen_buffer_t buffers[2] { nullptr, nullptr };
    void* bufferData[2] { nullptr, nullptr };
    int bufferStride[2] { 0, 0 };
    int bufferIndex { 0 };
    int width { 0 };
    int height { 0 };
    int x { 0 };
    int y { 0 };
    gboolean visible { FALSE };
    gboolean buffersCreated { FALSE };
    guint64 renderCount { 0 };
    CString groupName;
    CString windowId;
};

WEBKIT_DEFINE_FINAL_TYPE(WPEToplevelBB10, wpe_toplevel_bb10, WPE_TYPE_TOPLEVEL, WPEToplevel)

static void wpeToplevelBB10DestroyBuffers(WPEToplevelBB10* toplevel)
{
    auto* priv = toplevel->priv;
    if (!priv->buffersCreated)
        return;
    screen_destroy_window_buffers(priv->window);
    priv->buffersCreated = FALSE;
    priv->buffers[0] = priv->buffers[1] = nullptr;
    priv->bufferData[0] = priv->bufferData[1] = nullptr;
    priv->bufferStride[0] = priv->bufferStride[1] = 0;
}

static gboolean wpeToplevelBB10CreateBuffers(WPEToplevelBB10* toplevel, int width, int height)
{
    auto* priv = toplevel->priv;
    if (width <= 0 || height <= 0)
        return FALSE;

    wpeToplevelBB10DestroyBuffers(toplevel);

    int size[2] = { width, height };
    screen_set_window_property_iv(priv->window, SCREEN_PROPERTY_SIZE, size);
    screen_set_window_property_iv(priv->window, SCREEN_PROPERTY_BUFFER_SIZE, size);
    /* Screen does not derive the source/viewport rectangles from SIZE; without
     * these a child window smaller than the display samples the wrong region
     * and composites as blank. */
    int origin[2] = { 0, 0 };
    screen_set_window_property_iv(priv->window, SCREEN_PROPERTY_SOURCE_POSITION, origin);
    screen_set_window_property_iv(priv->window, SCREEN_PROPERTY_SOURCE_SIZE, size);
    screen_set_window_property_iv(priv->window, SCREEN_PROPERTY_VIEWPORT_POSITION, origin);
    screen_set_window_property_iv(priv->window, SCREEN_PROPERTY_VIEWPORT_SIZE, size);

    if (screen_create_window_buffers(priv->window, 2) != 0) {
        g_warning("WPEToplevelBB10: failed to create window buffers");
        return FALSE;
    }

    if (screen_get_window_property_pv(priv->window, SCREEN_PROPERTY_RENDER_BUFFERS,
            reinterpret_cast<void**>(priv->buffers)) != 0) {
        g_warning("WPEToplevelBB10: failed to get render buffers");
        return FALSE;
    }

    for (int i = 0; i < 2; ++i) {
        int stride = 0;
        void* data = nullptr;
        screen_get_buffer_property_pv(priv->buffers[i], SCREEN_PROPERTY_POINTER, &data);
        screen_get_buffer_property_iv(priv->buffers[i], SCREEN_PROPERTY_STRIDE, &stride);
        priv->bufferData[i] = data;
        priv->bufferStride[i] = stride;
    }

    priv->buffersCreated = TRUE;
    priv->width = width;
    priv->height = height;

    // Start with a black window so nothing uninitialised is shown while the
    // first frame is being produced.
    for (int i = 0; i < 2; ++i) {
        if (priv->bufferData[i] && priv->bufferStride[i])
            memset(priv->bufferData[i], 0, static_cast<size_t>(priv->bufferStride[i]) * height);
    }
    int dirty[4] = { 0, 0, width, height };
    screen_post_window(priv->window, priv->buffers[0], 1, dirty, 0);

    return TRUE;
}

static gboolean wpeToplevelBB10EnsureWindow(WPEToplevelBB10* toplevel)
{
    auto* priv = toplevel->priv;
    if (priv->window)
        return TRUE;
    if (g_getenv("BB10_NO_WINDOW"))
        return FALSE;

    auto* display = wpe_toplevel_get_display(WPE_TOPLEVEL(toplevel));
    if (!wpeDisplayBB10EnsureConnected(display))
        return FALSE;
    priv->context = wpeDisplayBB10GetContext(display);

    bool adopted = false;
    // The embedder can hand the engine an existing application window (the
    // app's own Screen window in the same process and context) instead of the
    // engine creating a child window: the navigator only presents app windows.
    if (priv->groupName.length() && g_getenv("BROCHURE_ADOPT_APP_WINDOW")) {
        int windowCount = 0;
        screen_get_context_property_iv(priv->context, SCREEN_PROPERTY_WINDOW_COUNT, &windowCount);
        if (windowCount > 0) {
            screen_window_t* windows = new screen_window_t[windowCount];
            screen_get_context_property_pv(priv->context, SCREEN_PROPERTY_WINDOWS, reinterpret_cast<void**>(windows));
            for (int i = 0; i < windowCount; ++i) {
                char group[256] = { 0 };
                if (screen_get_window_property_cv(windows[i], SCREEN_PROPERTY_GROUP, sizeof(group) - 1, group) != 0)
                    continue;
                if (strcmp(priv->groupName.data(), group) == 0) {
                    priv->window = windows[i];
                    adopted = true;
                    int adoptedSize[2] = { 0, 0 }, adoptedVisible = 0;
                    screen_get_window_property_iv(priv->window, SCREEN_PROPERTY_SIZE, adoptedSize);
                    screen_get_window_property_iv(priv->window, SCREEN_PROPERTY_VISIBLE, &adoptedVisible);
                    g_message("WPEToplevelBB10: adopted the application window size=%dx%d visible=%d",
                        adoptedSize[0], adoptedSize[1], adoptedVisible);
                    break;
                }
            }
            delete[] windows;
        }
    }

    if (!priv->window) {
        int windowType = priv->groupName.length() ? SCREEN_CHILD_WINDOW : SCREEN_APPLICATION_WINDOW;
        if (screen_create_window_type(&priv->window, priv->context, windowType) != 0) {
            g_warning("WPEToplevelBB10: failed to create the Screen window");
            priv->window = nullptr;
            return FALSE;
        }
    }

    if (!adopted && priv->windowId.length())
        screen_set_window_property_cv(priv->window, SCREEN_PROPERTY_ID_STRING,
            priv->windowId.length(), priv->windowId.data());

    if (!adopted && priv->groupName.length()) {
        if (screen_join_window_group(priv->window, priv->groupName.data()) != 0)
            g_warning("WPEToplevelBB10: failed to join window group '%s'", priv->groupName.data());
    }

    int usage = SCREEN_USAGE_WRITE | SCREEN_USAGE_NATIVE;
    screen_set_window_property_iv(priv->window, SCREEN_PROPERTY_USAGE, &usage);
    int format = SCREEN_FORMAT_RGBX8888;
    screen_set_window_property_iv(priv->window, SCREEN_PROPERTY_FORMAT, &format);
    int sensitivity = SCREEN_SENSITIVITY_TEST;
    screen_set_window_property_iv(priv->window, SCREEN_PROPERTY_SENSITIVITY, &sensitivity);
    int zorder = 1;
    screen_set_window_property_iv(priv->window, SCREEN_PROPERTY_ZORDER, &zorder);

    if (priv->x || priv->y) {
        int position[2] = { priv->x, priv->y };
        screen_set_window_property_iv(priv->window, SCREEN_PROPERTY_POSITION, position);
    }

    wpeToplevelBB10CreateBuffers(toplevel, priv->width, priv->height);

    if (priv->visible) {
        int value = 1;
        screen_set_window_property_iv(priv->window, SCREEN_PROPERTY_VISIBLE, &value);
    }
    return TRUE;
}

static void wpeToplevelBB10Constructed(GObject* object)
{
    G_OBJECT_CLASS(wpe_toplevel_bb10_parent_class)->constructed(object);

    auto* toplevel = WPE_TOPLEVEL_BB10(object);
    auto* priv = toplevel->priv;
    auto* display = wpe_toplevel_get_display(WPE_TOPLEVEL(object));
    if (const char* groupName = wpeDisplayBB10GetGroupName(display))
        priv->groupName = CString(groupName);
    if (const char* windowId = wpeDisplayBB10GetWindowId(display))
        priv->windowId = CString(windowId);
    priv->width = wpeDisplayBB10GetWidth(display);
    priv->height = wpeDisplayBB10GetHeight(display);
    if (priv->width <= 0)
        priv->width = 720;
    if (priv->height <= 0)
        priv->height = 720;

    wpe_toplevel_state_changed(WPE_TOPLEVEL(object), WPE_TOPLEVEL_STATE_ACTIVE);
}

static void wpeToplevelBB10Dispose(GObject* object)
{
    auto* priv = WPE_TOPLEVEL_BB10(object)->priv;
    wpeToplevelBB10DestroyBuffers(WPE_TOPLEVEL_BB10(object));
    if (priv->window) {
        screen_destroy_window(priv->window);
        priv->window = nullptr;
    }
    G_OBJECT_CLASS(wpe_toplevel_bb10_parent_class)->dispose(object);
}

static WPEScreen* wpeToplevelBB10GetScreen(WPEToplevel* toplevel)
{
    return wpe_display_get_screen(wpe_toplevel_get_display(toplevel), 0);
}

static gboolean wpeToplevelBB10Resize(WPEToplevel* toplevel, int width, int height)
{
    auto* priv = WPE_TOPLEVEL_BB10(toplevel)->priv;
    if (width <= 0 || height <= 0)
        return FALSE;

    /* A redundant setGeometry must not destroy/recreate the Screen buffers:
     * the new buffers are zeroed and can leave the page window black until a
     * new frame arrives. */
    if (priv->width == width && priv->height == height && priv->buffersCreated)
        return TRUE;

    priv->width = width;
    priv->height = height;
    if (wpeToplevelBB10EnsureWindow(WPE_TOPLEVEL_BB10(toplevel)))
        wpeToplevelBB10CreateBuffers(WPE_TOPLEVEL_BB10(toplevel), width, height);
    wpe_toplevel_resized(toplevel, width, height);
    wpe_toplevel_foreach_view(toplevel, [](WPEToplevel* toplevel, WPEView* view, gpointer) -> gboolean {
        int w, h;
        wpe_toplevel_get_size(toplevel, &w, &h);
        wpe_view_resized(view, w, h);
        return FALSE;
    }, nullptr);
    return TRUE;
}

static gboolean wpeToplevelBB10SetFullscreen(WPEToplevel* toplevel, gboolean fullscreen)
{
    auto state = wpe_toplevel_get_state(toplevel);
    if (fullscreen)
        state = static_cast<WPEToplevelState>(state | WPE_TOPLEVEL_STATE_FULLSCREEN);
    else
        state = static_cast<WPEToplevelState>(state & ~WPE_TOPLEVEL_STATE_FULLSCREEN);
    wpe_toplevel_state_changed(toplevel, state);
    return TRUE;
}

static void wpe_toplevel_bb10_class_init(WPEToplevelBB10Class* toplevelClass)
{
    GObjectClass* objectClass = G_OBJECT_CLASS(toplevelClass);
    objectClass->constructed = wpeToplevelBB10Constructed;
    objectClass->dispose = wpeToplevelBB10Dispose;

    WPEToplevelClass* parentClass = WPE_TOPLEVEL_CLASS(toplevelClass);
    parentClass->get_screen = wpeToplevelBB10GetScreen;
    parentClass->resize = wpeToplevelBB10Resize;
    parentClass->set_fullscreen = wpeToplevelBB10SetFullscreen;
}

void wpe_toplevel_bb10_set_group_name(WPEToplevel* toplevel, const char* groupName)
{
    auto* priv = WPE_TOPLEVEL_BB10(toplevel)->priv;
    priv->groupName = CString(groupName ? groupName : "");
    if (priv->window && priv->groupName.length())
        screen_join_window_group(priv->window, priv->groupName.data());
}

void wpe_toplevel_bb10_set_window_id(WPEToplevel* toplevel, const char* windowId)
{
    auto* priv = WPE_TOPLEVEL_BB10(toplevel)->priv;
    priv->windowId = CString(windowId ? windowId : "");
    if (priv->window && priv->windowId.length())
        screen_set_window_property_cv(priv->window, SCREEN_PROPERTY_ID_STRING,
            priv->windowId.length(), priv->windowId.data());
}

void wpe_toplevel_bb10_set_position(WPEToplevel* toplevel, int x, int y)
{
    auto* priv = WPE_TOPLEVEL_BB10(toplevel)->priv;
    priv->x = x;
    priv->y = y;
    if (!priv->window)
        return;
    int position[2] = { x, y };
    screen_set_window_property_iv(priv->window, SCREEN_PROPERTY_POSITION, position);
}

void wpe_toplevel_bb10_get_position(WPEToplevel* toplevel, int* x, int* y)
{
    auto* priv = WPE_TOPLEVEL_BB10(toplevel)->priv;
    if (x)
        *x = priv->x;
    if (y)
        *y = priv->y;
}

gpointer wpe_toplevel_bb10_get_window(WPEToplevel* toplevel)
{
    return WPE_TOPLEVEL_BB10(toplevel)->priv->window;
}

void wpe_toplevel_bb10_set_zorder(WPEToplevel* toplevel, int zorder)
{
    auto* priv = WPE_TOPLEVEL_BB10(toplevel)->priv;
    if (!wpeToplevelBB10EnsureWindow(WPE_TOPLEVEL_BB10(toplevel)) || !priv->window)
        return;
    screen_set_window_property_iv(priv->window, SCREEN_PROPERTY_ZORDER, &zorder);
}

int wpe_toplevel_bb10_get_zorder(WPEToplevel* toplevel)
{
    auto* priv = WPE_TOPLEVEL_BB10(toplevel)->priv;
    if (!wpeToplevelBB10EnsureWindow(WPE_TOPLEVEL_BB10(toplevel)) || !priv->window)
        return 0;
    int zorder = 0;
    screen_get_window_property_iv(priv->window, SCREEN_PROPERTY_ZORDER, &zorder);
    return zorder;
}

guint64 wpe_toplevel_bb10_get_render_count(WPEToplevel* toplevel)
{
    return WPE_TOPLEVEL_BB10(toplevel)->priv->renderCount;
}

void wpe_toplevel_bb10_set_sensitivity(WPEToplevel* toplevel, const char* mode)
{
    auto* priv = WPE_TOPLEVEL_BB10(toplevel)->priv;
    if (!wpeToplevelBB10EnsureWindow(WPE_TOPLEVEL_BB10(toplevel)) || !priv->window)
        return;
    int value = SCREEN_SENSITIVITY_TEST;
    if (mode && strstr(mode, "Always"))
        value = SCREEN_SENSITIVITY_ALWAYS;
    else if (mode && (strstr(mode, "Never") || strstr(mode, "None")))
        value = SCREEN_SENSITIVITY_NEVER;
    screen_set_window_property_iv(priv->window, SCREEN_PROPERTY_SENSITIVITY, &value);
}

void wpe_toplevel_bb10_set_visible(WPEToplevel* toplevel, gboolean visible)
{
    auto* priv = WPE_TOPLEVEL_BB10(toplevel)->priv;
    priv->visible = visible;
    if (!priv->window)
        return;
    int value = visible ? 1 : 0;
    screen_set_window_property_iv(priv->window, SCREEN_PROPERTY_VISIBLE, &value);
}

static gboolean wpeToplevelBB10QuadEnabled()
{
    const char* value = g_getenv("BB10_PRESENT_QUAD");
    return value && *value && g_strcmp0(value, "0") != 0;
}

void wpe_toplevel_bb10_render_buffer(WPEToplevel* toplevel, WPEBufferSHM* buffer,
    const WPERectangle*, guint)
{
    auto* priv = WPE_TOPLEVEL_BB10(toplevel)->priv;
    if (wpeToplevelBB10QuadEnabled()) {
        ++priv->renderCount;
        static int skipped = 0;
        if (++skipped <= 3)
            g_printerr("WPEToplevelBB10: quad path active, skipped CPU copy/post (frame %d)\n", skipped);
        return;
    }
    if (!wpeToplevelBB10EnsureWindow(WPE_TOPLEVEL_BB10(toplevel)))
        return;
    if (!priv->buffersCreated || !priv->buffers[0])
        return;
    ++priv->renderCount;

    gsize size = 0;
    const auto* source = static_cast<const uint8_t*>(g_bytes_get_data(wpe_buffer_shm_get_data(buffer), &size));
    int sourceStride = wpe_buffer_shm_get_stride(buffer);
    int width = std::min(wpe_buffer_get_width(WPE_BUFFER(buffer)), priv->width);
    int height = std::min(wpe_buffer_get_height(WPE_BUFFER(buffer)), priv->height);
    if (!source || sourceStride <= 0 || width <= 0 || height <= 0)
        return;

    int index = priv->bufferIndex;
    auto* destination = static_cast<uint8_t*>(priv->bufferData[index]);
    int destinationStride = priv->bufferStride[index];
    if (!destination || destinationStride <= 0)
        return;

    size_t rowBytes = static_cast<size_t>(width) * 4;
    for (int y = 0; y < height; ++y)
        memcpy(destination + static_cast<size_t>(y) * destinationStride,
            source + static_cast<size_t>(y) * sourceStride, rowBytes);
    static int frames = 0;
    ++frames;
    if (frames <= 3 || frames == 10 || frames % 200 == 0) {
        const uint8_t* c = source + (size_t)(height / 2) * (size_t)sourceStride + (size_t)(width / 2) * 4;
        g_printerr("WPEToplevelBB10: render_buffer %d %dx%d idx=%d src_center=%d,%d,%d\n",
            frames, width, height, index, c[0], c[1], c[2]);
    }
    if (frames == 10) {
        FILE* f = fopen("/tmp/ui-frame-10.ppm", "w");
        if (f) {
            fprintf(f, "P6\n%d %d\n255\n", width, height);
            for (int y = 0; y < height; ++y) {
                const uint8_t* row = source + (size_t)y * (size_t)sourceStride;
                for (int x = 0; x < width; ++x)
                    fwrite(row + (size_t)x * 4, 1, 3, f);
            }
            fclose(f);
        }
    }

    int dirty[4] = { 0, 0, width, height };
    if (!g_getenv("BB10_NO_POST")) {
        int rc = screen_post_window(priv->window, priv->buffers[index], 1, dirty, 0);
        static int postLogCount = 0;
        if (postLogCount < 8) {
            ++postLogCount;
            g_printerr("WPEToplevelBB10: post %dx%d rc=%d visible=%d z=%d\n",
                width, height, rc, priv->visible, wpe_toplevel_bb10_get_zorder(toplevel));
        }
    }
    priv->bufferIndex = (index + 1) % 2;

    /* Do not auto-show on paint: hidden background tabs keep rendering now
     * (the WPE view stays mapped), and showing their Screen window here would
     * make every tab visible at once. */
}


gboolean wpe_toplevel_bb10_dump_ppm(WPEToplevel* toplevel, const char* path)
{
    auto* priv = WPE_TOPLEVEL_BB10(toplevel)->priv;
    if (!wpeToplevelBB10EnsureWindow(WPE_TOPLEVEL_BB10(toplevel)))
        return FALSE;
    if (!priv->buffersCreated || !priv->buffers[0] || !path)
        return FALSE;

    int rect[4] = { 0, 0, priv->width, priv->height };
    if (screen_read_window(priv->window, priv->buffers[0], 1, rect, 0) != 0)
        return FALSE;

    void* data = nullptr;
    int stride = 0;
    screen_get_buffer_property_pv(priv->buffers[0], SCREEN_PROPERTY_POINTER, &data);
    screen_get_buffer_property_iv(priv->buffers[0], SCREEN_PROPERTY_STRIDE, &stride);
    if (!data || stride <= 0)
        return FALSE;

    FILE* file = fopen(path, "wb");
    if (!file)
        return FALSE;
    fprintf(file, "P6\n%d %d\n255\n", priv->width, priv->height);

    auto* source = static_cast<const unsigned char*>(data);
    for (int y = 0; y < priv->height; ++y) {
        const unsigned char* row = source + static_cast<size_t>(y) * stride;
        for (int x = 0; x < priv->width; ++x) {
            unsigned char pixel[3] = { row[x * 4 + 2], row[x * 4 + 1], row[x * 4 + 0] };
            fwrite(pixel, 1, 3, file);
        }
    }
    fclose(file);
    return TRUE;
}
