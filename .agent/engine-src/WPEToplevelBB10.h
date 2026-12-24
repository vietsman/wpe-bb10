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

#pragma once

#if !defined(__WPE_BB10_H_INSIDE__) && !defined(BUILDING_WEBKIT)
#error "Only <wpe/bb10/wpe-bb10.h> can be included directly."
#endif

#include <glib-object.h>
#include <wpe/WPEBufferSHM.h>
#include <wpe/wpe-platform.h>

G_BEGIN_DECLS

#define WPE_TYPE_TOPLEVEL_BB10 (wpe_toplevel_bb10_get_type())
WPE_API G_DECLARE_FINAL_TYPE(WPEToplevelBB10, wpe_toplevel_bb10, WPE, TOPLEVEL_BB10, WPEToplevel)

WPE_API void wpe_toplevel_bb10_set_group_name(WPEToplevel* toplevel, const char* group_name);
WPE_API void wpe_toplevel_bb10_set_window_id(WPEToplevel* toplevel, const char* window_id);
WPE_API void wpe_toplevel_bb10_set_position(WPEToplevel* toplevel, int x, int y);
WPE_API void wpe_toplevel_bb10_get_position(WPEToplevel* toplevel, int* x, int* y);
WPE_API gpointer wpe_toplevel_bb10_get_window(WPEToplevel* toplevel);
WPE_API void wpe_toplevel_bb10_set_zorder(WPEToplevel* toplevel, int zorder);
WPE_API int wpe_toplevel_bb10_get_zorder(WPEToplevel* toplevel);
WPE_API gboolean wpe_toplevel_bb10_get_visible(WPEToplevel* toplevel);
WPE_API const char* wpe_toplevel_bb10_get_group_name(WPEToplevel* toplevel);
WPE_API guint64 wpe_toplevel_bb10_get_render_count(WPEToplevel* toplevel);
WPE_API void wpe_toplevel_bb10_set_sensitivity(WPEToplevel* toplevel, const char* mode);
WPE_API void wpe_toplevel_bb10_set_visible(WPEToplevel* toplevel, gboolean visible);
WPE_API void wpe_toplevel_bb10_render_buffer(WPEToplevel* toplevel, WPEBufferSHM* buffer,
    const WPERectangle* damage_rects, guint n_damage_rects);
WPE_API gboolean wpe_toplevel_bb10_dump_ppm(WPEToplevel* toplevel, const char* path);

G_END_DECLS
