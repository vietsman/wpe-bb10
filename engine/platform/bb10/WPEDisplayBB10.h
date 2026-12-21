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
#include <wpe/wpe-platform.h>

G_BEGIN_DECLS

#define WPE_TYPE_DISPLAY_BB10 (wpe_display_bb10_get_type())
WPE_API G_DECLARE_FINAL_TYPE(WPEDisplayBB10, wpe_display_bb10, WPE, DISPLAY_BB10, WPEDisplay)

/* @group_name is the Screen window group of the host (Cascades
 * ForeignWindowControl::windowGroup), or NULL to create a top-level
 * SCREEN_APPLICATION_WINDOW. @window_id is an optional ID string used by the
 * host to identify the page window. */
WPE_API WPEDisplay* wpe_display_bb10_new(const char* group_name, const char* window_id, GError** error);

/* Read the current display contents into a PPM file. */
WPE_API gboolean wpe_display_bb10_capture_display(WPEDisplay* display, const char* path);
WPE_API gpointer wpe_display_bb10_get_context(WPEDisplay* display);

G_END_DECLS
