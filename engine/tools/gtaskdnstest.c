#include <gio/gio.h>
#include <stdio.h>
static GMainLoop* loop;
static int remaining;
static void done(GObject* src, GAsyncResult* res, gpointer data) {
    GError* err = NULL;
    GList* list = g_resolver_lookup_by_name_finish(G_RESOLVER(src), res, &err);
    printf("%s -> %s%s%s\n", (char*)data, list ? "OK" : "ERR", err ? " " : "", err ? err->message : "");
    fflush(stdout);
    if (list) g_list_free_full(list, g_object_unref);
    if (err) g_error_free(err);
    if (--remaining == 0) g_main_loop_quit(loop);
}
static gboolean timeout_cb(gpointer d) { (void)d; printf("TIMEOUT remaining=%d\n", remaining); fflush(stdout); g_main_loop_quit(loop); return G_SOURCE_REMOVE; }
int main(int argc, char** argv) {
    GResolver* r = g_resolver_get_default();
    loop = g_main_loop_new(NULL, FALSE);
    remaining = argc - 1;
    for (int i = 1; i < argc; ++i)
        g_resolver_lookup_by_name_async(r, argv[i], NULL, done, argv[i]);
    g_timeout_add_seconds(10, timeout_cb, NULL);
    g_main_loop_run(loop);
    return 0;
}
