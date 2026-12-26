#include <libsoup/soup.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct { int idx; GInputStream* stream; char* buf; long total; } Item;
static int done = 0, total = 0;
static int prio = G_PRIORITY_DEFAULT;
static GMainLoop* loop;
static gboolean timeout_cb(gpointer d) { (void)d; printf("TIMEOUT done=%d/%d\n", done, total); fflush(stdout); g_main_loop_quit(loop); return G_SOURCE_REMOVE; }
static void read_cb(GObject* src, GAsyncResult* res, gpointer data) {
    Item* it = data;
    GError* err = NULL;
    gssize n = g_input_stream_read_finish(G_INPUT_STREAM(src), res, &err);
    if (n > 0) {
        it->total += n;
        g_input_stream_read_async(it->stream, it->buf, 8192, prio, NULL, read_cb, it);
        return;
    }
    printf("DONE %d bytes=%ld%s%s\n", it->idx, it->total, err ? " err=" : "", err ? err->message : "");
    fflush(stdout);
    if (err) g_error_free(err);
    g_object_unref(it->stream);
    g_free(it->buf); g_free(it);
    if (++done == total) g_main_loop_quit(loop);
}
static void send_cb(GObject* src, GAsyncResult* res, gpointer data) {
    Item* it = data;
    GError* err = NULL;
    GInputStream* stream = soup_session_send_finish(SOUP_SESSION(src), res, &err);
    if (!stream) {
        printf("SENDFAIL %d err=%s\n", it->idx, err ? err->message : "?");
        fflush(stdout);
        if (err) g_error_free(err);
        g_free(it->buf); g_free(it);
        if (++done == total) g_main_loop_quit(loop);
        return;
    }
    it->stream = stream;
    g_input_stream_read_async(stream, it->buf, 8192, prio, NULL, read_cb, it);
}
int main(int argc, char** argv) {
    const char* url = argc > 1 ? argv[1] : "http://192.168.0.100:8130/simple.png?st=%d";
    total = argc > 2 ? atoi(argv[2]) : 20;
    SoupSession* s = soup_session_new_with_options("max-conns", 256, "max-conns-per-host", 6, "idle-timeout", 115, "timeout", 0, NULL);
    loop = g_main_loop_new(NULL, FALSE);
    if (getenv("ASYNC_PRIO")) prio = atoi(getenv("ASYNC_PRIO"));
    const char* ckdb = getenv("COOKIE_DB");
    if (ckdb) {
        SoupCookieJar* jar = soup_cookie_jar_db_new(ckdb, FALSE);
        soup_session_add_feature(s, SOUP_SESSION_FEATURE(jar));
        g_object_unref(jar);
    }
    if (getenv("ADD_FEATURES")) {
        soup_session_add_feature_by_type(s, SOUP_TYPE_CONTENT_SNIFFER);
        soup_session_add_feature_by_type(s, SOUP_TYPE_AUTH_NTLM);
        soup_session_add_feature_by_type(s, SOUP_TYPE_HSTS_ENFORCER);
        soup_session_add_feature_by_type(s, SOUP_TYPE_WEBSOCKET_EXTENSION_MANAGER);
    }
    for (int i = 0; i < total; ++i) {
        char u[512]; snprintf(u, sizeof u, url, i);
        SoupMessage* msg = soup_message_new("GET", u);
        Item* it = calloc(1, sizeof *it); it->idx = i; it->buf = malloc(8192);
        soup_session_send_async(s, msg, prio, NULL, send_cb, it);
        g_object_unref(msg);
    }
    g_timeout_add_seconds(10, timeout_cb, NULL);
    g_main_loop_run(loop);
    return 0;
}
