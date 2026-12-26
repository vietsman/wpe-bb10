#include <libsoup/soup.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int done = 0;
static int total = 0;
static GMainLoop* loop;
static gboolean timeout_cb(gpointer d) { (void)d; printf("TIMEOUT done=%d/%d\n", done, total); fflush(stdout); g_main_loop_quit(loop); return G_SOURCE_REMOVE; }
static void cb(GObject* src, GAsyncResult* res, gpointer data) {
    GError* err = NULL;
    GBytes* bytes = soup_session_send_and_read_finish(SOUP_SESSION(src), res, &err);
    long n = bytes ? (long)g_bytes_get_size(bytes) : -1;
    printf("DONE %d bytes=%ld%s%s\n", GPOINTER_TO_INT(data), n, err ? " err=" : "", err ? err->message : "");
    fflush(stdout);
    if (bytes) g_bytes_unref(bytes);
    if (err) g_error_free(err);
    if (++done == total) g_main_loop_quit(loop);
}
int main(int argc, char** argv) {
    const char* url = argc > 1 ? argv[1] : "http://192.168.0.100:8123/simple.png?x=%d";
    total = argc > 2 ? atoi(argv[2]) : 20;
    SoupSession* s = soup_session_new_with_options("max-conns", 256, "max-conns-per-host", 6, "idle-timeout", 115, "timeout", 0, NULL);
    loop = g_main_loop_new(NULL, FALSE);
    for (int i = 0; i < total; ++i) {
        char u[512]; snprintf(u, sizeof u, url, i);
        SoupMessage* msg = soup_message_new("GET", u);
        soup_session_send_and_read_async(s, msg, G_PRIORITY_DEFAULT, NULL, cb, GINT_TO_POINTER(i));
        g_object_unref(msg);
    }
    g_timeout_add_seconds(10, timeout_cb, NULL);
    g_main_loop_run(loop);
    return 0;
}
