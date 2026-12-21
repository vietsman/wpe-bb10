/* G1 gate: render a local HTML page with WPEPlatform headless and save a PNG.
 *
 * Cross-build (after WPE is installed); see tests/build-headless-snapshot.sh.
 * The snapshot is BGRA8; libpng receives RGBA8 rows.
 */
#include <dlfcn.h>
#define UNW_LOCAL_ONLY
#include <libunwind.h>
#include <errno.h>
#include <signal.h>
#include <unistd.h>
#include <png.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <gio/gio.h>
#include <wpe/headless/wpe-headless.h>
#include <wpe/wpe-platform.h>
#include <wpe/webkit.h>

/* The dynamic linker resolves this definition for libWPEWebKit's abort()
 * calls too, so record the direct caller before dying. */
void
abort(void)
{
    void *caller = __builtin_return_address(0);
    Dl_info info;
    char line[512];
    int len;
    if (dladdr(caller, &info) && info.dli_fname) {
        unsigned long off = (unsigned long)caller - (unsigned long)info.dli_fbase;
        len = snprintf(line, sizeof line, "[g1] abort from %s + 0x%lx (%s)\n",
                       info.dli_fname, off, info.dli_sname ? info.dli_sname : "?");
    } else {
        len = snprintf(line, sizeof line, "[g1] abort from 0x%lx\n", (unsigned long)caller);
    }
    write(2, line, len);
    _exit(134);
}

static GMainLoop *loop;
static const char *output_path = "headless.png";
static int exit_code = 1;

static void
crash_handler(int sig)
{
    char line[512];
    int len = snprintf(line, sizeof line, "[g1] signal %d\n", sig);
    write(2, line, len);

    unw_context_t context;
    unw_cursor_t cursor;
    if (unw_getcontext(&context) < 0 || unw_init_local(&cursor, &context) < 0) {
        write(2, "[g1] unwind init failed\n", 25);
        _exit(128 + sig);
    }

    for (int i = 0; i < 40; i++) {
        unw_word_t ip = 0;
        if (unw_get_reg(&cursor, UNW_REG_IP, &ip) < 0 || !ip)
            break;
        Dl_info info;
        if (dladdr((void *)ip, &info) && info.dli_fname) {
            unsigned long off = (unsigned long)ip - (unsigned long)info.dli_fbase;
            len = snprintf(line, sizeof line, "#%d %s + 0x%lx\n", i, info.dli_fname, off);
        } else {
            len = snprintf(line, sizeof line, "#%d 0x%lx\n", i, (unsigned long)ip);
        }
        write(2, line, len);
        if (unw_step(&cursor) <= 0)
            break;
    }
    _exit(128 + sig);
}

static void
write_png(const char *path, const unsigned char *bgra, int width, int height, unsigned stride)
{
    FILE *file = fopen(path, "wb");
    if (!file) {
        fprintf(stderr, "open %s: %s\n", path, strerror(errno));
        return;
    }

    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    png_infop info = png ? png_create_info_struct(png) : NULL;
    if (!png || !info || setjmp(png_jmpbuf(png))) {
        fprintf(stderr, "libpng failed\n");
        if (png)
            png_destroy_write_struct(&png, info ? &info : NULL);
        fclose(file);
        return;
    }

    png_init_io(png, file);
    png_set_IHDR(png, info, width, height, 8, PNG_COLOR_TYPE_RGB,
                 PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
    png_write_info(png, info);

    unsigned char *row = malloc((size_t)width * 3);
    for (int y = 0; y < height; y++) {
        const unsigned char *src = bgra + (size_t)y * stride;
        for (int x = 0; x < width; x++) {
            row[x * 3 + 0] = src[x * 4 + 2];
            row[x * 3 + 1] = src[x * 4 + 1];
            row[x * 3 + 2] = src[x * 4 + 0];
        }
        png_write_row(png, row);
    }
    free(row);
    png_write_end(png, NULL);
    png_destroy_write_struct(&png, &info);
    fclose(file);
    fprintf(stderr, "wrote %s (%dx%d)\n", path, width, height);
    exit_code = 0;
}

static void
snapshot_ready(GObject *source, GAsyncResult *result, gpointer user_data)
{
    GError *error = NULL;
    WebKitImage *image = webkit_web_view_get_snapshot_finish(WEBKIT_WEB_VIEW(source), result, &error);
    if (!image) {
        fprintf(stderr, "snapshot failed: %s\n", error ? error->message : "unknown");
        g_clear_error(&error);
        g_main_loop_quit(loop);
        return;
    }

    GBytes *bytes = webkit_image_as_bytes(image);
    gsize size = 0;
    const unsigned char *data = g_bytes_get_data(bytes, &size);
    write_png(output_path, data, webkit_image_get_width(image), webkit_image_get_height(image),
              webkit_image_get_stride(image));
    if (size == 0)
        fprintf(stderr, "empty snapshot\n");
    g_bytes_unref(bytes);
    g_object_unref(image);
    g_main_loop_quit(loop);
}

static gboolean
load_failed(WebKitWebView *web_view, WebKitLoadEvent event, const char *uri,
            GError *error, gpointer user_data)
{
    fprintf(stderr, "load failed: %s: %s\n", uri ? uri : "?",
            error ? error->message : "unknown");
    g_main_loop_quit(loop);
    return FALSE;
}

static gboolean
watchdog(gpointer user_data)
{
    fprintf(stderr, "timeout waiting for load/snapshot\n");
    g_main_loop_quit(loop);
    return G_SOURCE_REMOVE;
}

static void
load_changed(WebKitWebView *web_view, WebKitLoadEvent event, gpointer user_data)
{
    if (event != WEBKIT_LOAD_FINISHED)
        return;
    webkit_web_view_get_snapshot(web_view, WEBKIT_SNAPSHOT_REGION_VISIBLE,
                                 WEBKIT_SNAPSHOT_OPTIONS_NONE, NULL, snapshot_ready, NULL);
}

int
main(int argc, char **argv)
{
    if (argc > 1)
        output_path = argv[1];

    g_setenv("WEBKIT_SKIA_ENABLE_CPU_RENDERING", "1", FALSE);
    signal(SIGABRT, crash_handler);
    signal(SIGSEGV, crash_handler);
    signal(SIGBUS, crash_handler);

    fprintf(stderr, "[g1] settings\n"); fflush(stderr);
    /* CPU rendering: BB10 has no usable EGL for WebKit's GPU path. */
    WebKitSettings *settings = webkit_settings_new();
    webkit_settings_set_enable_webgl(settings, FALSE);
    webkit_settings_set_enable_2d_canvas_acceleration(settings, FALSE);

    fprintf(stderr, "[g1] display\n"); fflush(stderr);
    WPEDisplay *display = wpe_display_headless_new();
    if (!display) {
        fprintf(stderr, "no headless display\n");
        return 1;
    }

    fprintf(stderr, "[g1] web_view\n"); fflush(stderr);
    WebKitWebView *web_view = g_object_new(WEBKIT_TYPE_WEB_VIEW,
                                           "display", display,
                                           "settings", settings,
                                           NULL);
    g_object_unref(settings);
    g_object_unref(display);

    fprintf(stderr, "[g1] view resize\n"); fflush(stderr);
    WPEView *view = webkit_web_view_get_wpe_view(web_view);
    if (view)
        wpe_toplevel_resize(wpe_view_get_toplevel(view), 720, 720);

    g_signal_connect(web_view, "load-changed", G_CALLBACK(load_changed), NULL);
    g_signal_connect(web_view, "load-failed", G_CALLBACK(load_failed), NULL);

    fprintf(stderr, "[g1] load_html\n"); fflush(stderr);
    webkit_web_view_load_html(web_view,
        "<html><body style='margin:0;background:#204060;color:#fff;font:32px sans-serif'>"
        "<h1 style='margin:24px'>BB10 WPE 2.54.4</h1>"
        "<p style='margin:24px'>Skia CPU raster, WPEPlatform headless.</p>"
        "<div style='margin:24px;width:320px;height:160px;background:#e0a040'></div>"
        "</body></html>", NULL);

    fprintf(stderr, "[g1] main loop\n"); fflush(stderr);
    loop = g_main_loop_new(NULL, FALSE);
    g_timeout_add_seconds(120, watchdog, NULL);
    g_main_loop_run(loop);
    g_main_loop_unref(loop);
    g_object_unref(web_view);
    return exit_code;
}
