/* BB10 WPE engine host.
 *
 * Creates a WPEDisplayBB10 (Screen), one WebKitWebView and loads a URL.
 *
 * Environment:
 *   BB10_WEBVIEW_GROUP  Screen window group to join (omit for a top-level window)
 *   BB10_WEBVIEW_ID     optional SCREEN_PROPERTY_ID_STRING
 *   BB10_START_URL      URL to load (default about:blank)
 */
#include <gio/gio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <wpe/bb10/wpe-bb10.h>
#include <wpe/headless/wpe-headless.h>
#include <wpe/webkit.h>

static GMainLoop* loop;
static const char* dumpPath;
static WebKitWebView* mainWebView;

static gboolean status_tick(gpointer)
{
    if (mainWebView) {
        fprintf(stderr, "[engine] loading=%d progress=%.2f uri=%s\n",
            webkit_web_view_is_loading(mainWebView),
            webkit_web_view_get_estimated_load_progress(mainWebView),
            webkit_web_view_get_uri(mainWebView) ? webkit_web_view_get_uri(mainWebView) : "?");
    }
    return G_SOURCE_CONTINUE;
}

static gboolean dump_and_quit(gpointer)
{
    if (dumpPath && mainWebView) {
        if (WPEView* view = webkit_web_view_get_wpe_view(mainWebView)) {
            if (WPEToplevel* toplevel = wpe_view_get_toplevel(view)) {
                gboolean ok = wpe_toplevel_bb10_dump_ppm(toplevel, dumpPath);
                fprintf(stderr, "[engine] dump %s: %s\n", dumpPath, ok ? "ok" : "failed");
            }
        }
    }
    if (loop)
        g_main_loop_quit(loop);
    return G_SOURCE_REMOVE;
}

static void load_changed(WebKitWebView* webView, WebKitLoadEvent event, gpointer)
{
    if (event != WEBKIT_LOAD_FINISHED)
        return;
    fprintf(stderr, "[engine] load finished\n");
    if (dumpPath)
        g_timeout_add(1500, dump_and_quit, nullptr);
}

static gboolean load_failed(WebKitWebView*, WebKitLoadEvent, const char* uri, GError* error, gpointer)
{
    fprintf(stderr, "[engine] load failed: %s: %s\n", uri ? uri : "?",
        error ? error->message : "unknown");
    return FALSE;
}

int main(int argc, char** argv)
{
    const char* group = getenv("BB10_WEBVIEW_GROUP");
    const char* windowId = getenv("BB10_WEBVIEW_ID");
    dumpPath = getenv("BB10_DUMP_PATH");
    const char* url = getenv("BB10_START_URL");
    if (!url || !*url)
        url = argc > 1 ? argv[1] : "about:blank";

    GError* error = nullptr;
    WPEDisplay* display = nullptr;
    if (g_getenv("BB10_USE_HEADLESS"))
        display = wpe_display_headless_new();
    else
        display = wpe_display_bb10_new(group, windowId, &error);
    if (!display) {
        fprintf(stderr, "[engine] no display: %s\n", error ? error->message : "unknown");
        return 1;
    }
    WebKitSettings* settings = webkit_settings_new();
    webkit_settings_set_enable_webgl(settings, FALSE);
    webkit_settings_set_enable_2d_canvas_acceleration(settings, FALSE);

    WebKitWebView* webView = WEBKIT_WEB_VIEW(g_object_new(WEBKIT_TYPE_WEB_VIEW,
        "display", display, "settings", settings, nullptr));
    mainWebView = webView;
    g_object_unref(settings);

    g_signal_connect(webView, "load-changed", G_CALLBACK(load_changed), nullptr);
    g_signal_connect(webView, "load-failed", G_CALLBACK(load_failed), nullptr);

    int width = 720;
    int height = 720;
    if (const char* w = g_getenv("BB10_WIDTH"))
        width = atoi(w);
    if (const char* h = g_getenv("BB10_HEIGHT"))
        height = atoi(h);
    if (WPEScreen* screen = wpe_display_get_screen(display, 0)) {
        int screenWidth = wpe_screen_get_width(screen);
        int screenHeight = wpe_screen_get_height(screen);
        if (!g_getenv("BB10_WIDTH") && screenWidth > 0)
            width = screenWidth;
        if (!g_getenv("BB10_HEIGHT") && screenHeight > 0)
            height = screenHeight;
    }

    if (WPEView* view = webkit_web_view_get_wpe_view(webView)) {
        if (WPEToplevel* toplevel = wpe_view_get_toplevel(view)) {
            int tw = 0, th = 0;
            wpe_toplevel_get_size(toplevel, &tw, &th);
            fprintf(stderr, "[engine] view %dx%d mapped=%d toplevel %dx%d\n",
                wpe_view_get_width(view), wpe_view_get_height(view),
                wpe_view_get_mapped(view), tw, th);
            wpe_toplevel_resize(toplevel, width, height);
            wpe_toplevel_get_size(toplevel, &tw, &th);
            fprintf(stderr, "[engine] after resize view %dx%d toplevel %dx%d\n",
                wpe_view_get_width(view), wpe_view_get_height(view), tw, th);
        } else
            fprintf(stderr, "[engine] no toplevel\n");
    } else
        fprintf(stderr, "[engine] no view\n");

    fprintf(stderr, "[engine] loading %s (%dx%d)%s%s\n", url, width, height,
        group ? " group=" : "", group ? group : "");

    if (const char* html = g_getenv("BB10_LOAD_HTML"))
        webkit_web_view_load_html(webView, html, nullptr);
    else
        webkit_web_view_load_uri(webView, url);

    loop = g_main_loop_new(nullptr, FALSE);
    g_timeout_add_seconds(2, status_tick, nullptr);
    g_main_loop_run(loop);

    g_object_unref(webView);
    g_object_unref(display);
    return 0;
}
