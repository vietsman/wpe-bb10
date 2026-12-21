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
#include "WPEScreenBB10.h"

#include <wtf/glib/GRefPtr.h>
#include <wtf/glib/WTFGType.h>

struct _WPEScreenBB10Private {
    GRefPtr<WPEScreenSyncObserver> syncObserver;
};

WEBKIT_DEFINE_FINAL_TYPE(WPEScreenBB10, wpe_screen_bb10, WPE_TYPE_SCREEN, WPEScreen)

typedef struct _WPEScreenSyncObserverBB10 WPEScreenSyncObserverBB10;
typedef struct _WPEScreenSyncObserverBB10Class WPEScreenSyncObserverBB10Class;
GType wpe_screen_sync_observer_bb10_get_type(void);

struct _WPEScreenSyncObserverBB10Private {
    GRefPtr<GSource> timer;
};

struct _WPEScreenSyncObserverBB10Class {
    WPEScreenSyncObserverClass parent_class;
};

#define WPE_TYPE_SCREEN_SYNC_OBSERVER_BB10 (wpe_screen_sync_observer_bb10_get_type())
#define WPE_SCREEN_SYNC_OBSERVER_BB10(obj) (G_TYPE_CHECK_INSTANCE_CAST((obj), WPE_TYPE_SCREEN_SYNC_OBSERVER_BB10, WPEScreenSyncObserverBB10))

WEBKIT_DEFINE_FINAL_TYPE(WPEScreenSyncObserverBB10, wpe_screen_sync_observer_bb10, WPE_TYPE_SCREEN_SYNC_OBSERVER, WPEScreenSyncObserver)

static gboolean wpeScreenSyncObserverBB10Tick(gpointer userData)
{
    auto* observer = WPE_SCREEN_SYNC_OBSERVER(userData);
    auto* observerClass = WPE_SCREEN_SYNC_OBSERVER_GET_CLASS(observer);
    if (observerClass->sync)
        observerClass->sync(observer);
    return G_SOURCE_CONTINUE;
}

static void wpeScreenSyncObserverBB10Start(WPEScreenSyncObserver* observer)
{
    auto* priv = WPE_SCREEN_SYNC_OBSERVER_BB10(observer)->priv;
    if (priv->timer)
        return;
    priv->timer = adoptGRef(g_timeout_source_new(16));
    g_source_set_name(priv->timer.get(), "WPE bb10 screen vblank");
    g_source_set_callback(priv->timer.get(), wpeScreenSyncObserverBB10Tick, observer, nullptr);
    g_source_attach(priv->timer.get(), g_main_context_get_thread_default());
}

static void wpeScreenSyncObserverBB10Stop(WPEScreenSyncObserver* observer)
{
    auto* priv = WPE_SCREEN_SYNC_OBSERVER_BB10(observer)->priv;
    if (!priv->timer)
        return;
    g_source_destroy(priv->timer.get());
    priv->timer = nullptr;
}

static void wpeScreenSyncObserverBB10Dispose(GObject* object)
{
    wpeScreenSyncObserverBB10Stop(WPE_SCREEN_SYNC_OBSERVER(object));
    G_OBJECT_CLASS(wpe_screen_sync_observer_bb10_parent_class)->dispose(object);
}

static void wpe_screen_sync_observer_bb10_class_init(WPEScreenSyncObserverBB10Class* observerClass)
{
    GObjectClass* objectClass = G_OBJECT_CLASS(observerClass);
    objectClass->dispose = wpeScreenSyncObserverBB10Dispose;
    WPEScreenSyncObserverClass* parentClass = WPE_SCREEN_SYNC_OBSERVER_CLASS(observerClass);
    parentClass->start = wpeScreenSyncObserverBB10Start;
    parentClass->stop = wpeScreenSyncObserverBB10Stop;
}

static void wpeScreenBB10Invalidate(WPEScreen*)
{
}

static WPEScreenSyncObserver* wpeScreenBB10GetSyncObserver(WPEScreen* screen)
{
    auto* priv = WPE_SCREEN_BB10(screen)->priv;
    if (!priv->syncObserver)
        priv->syncObserver = adoptGRef(WPE_SCREEN_SYNC_OBSERVER(g_object_new(WPE_TYPE_SCREEN_SYNC_OBSERVER_BB10, nullptr)));
    return priv->syncObserver.get();
}

static void wpe_screen_bb10_class_init(WPEScreenBB10Class* screenClass)
{
    WPEScreenClass* parentClass = WPE_SCREEN_CLASS(screenClass);
    parentClass->invalidate = wpeScreenBB10Invalidate;
    parentClass->get_sync_observer = wpeScreenBB10GetSyncObserver;
}
