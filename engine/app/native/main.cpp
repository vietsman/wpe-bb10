/*
 * Brochure browser shell (Phase 1).
 *
 * Owns the BB10 platform (window group, touch session), hosts the chrome
 * WebView served from the private brochure:// scheme, bridges chrome calls to
 * the bb10-engine control API, and forwards touches to the engine.
 */
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <bps/bps.h>
#include <bps/screen.h>
#include <gio/gio.h>
#include <gio/gunixinputstream.h>
#include <glib-unix.h>
#include <jsc/jsc.h>
#include <libsoup/soup.h>
#include <screen/screen.h>
#include <wpe/bb10/wpe-bb10.h>
#include <wpe/webkit.h>

#define ENGINE_HOST "127.0.0.1"
#define ENGINE_PORT 8765
#define ENGINE_TOKEN "gate0token"
#define INPUT_PORT 8766
#define GROUP_NAME "brochuregroup"

static WebKitWebView* chromeView;
static char chromeRoot[PATH_MAX];
static screen_context_t screenContext;
static screen_window_t appWindow;
/* One engine view per tab; the tab id is the engine view id. */
/* One engine view per tab. `state` is the engine's getState JSON
 * (url, title, loading, progress, canGoBack, canGoForward, geometry). */
typedef struct {
    int id;
    gchar* state;
} Tab;

static GHashTable* tabs;
static int activeTabId;

static void engine_load_url(const char* url);

static gchar* engine_post(const gchar* body)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return nullptr;
    struct sockaddr_in address;
    memset(&address, 0, sizeof address);
    address.sin_family = AF_INET;
    address.sin_port = htons(ENGINE_PORT);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(fd, (struct sockaddr*)&address, sizeof address) != 0) {
        close(fd);
        return nullptr;
    }
    gchar* request = g_strdup_printf(
        "POST /call HTTP/1.1\r\nHost: " ENGINE_HOST "\r\n"
        "Content-Type: application/x-www-form-urlencoded\r\n"
        "Content-Length: %zu\r\nConnection: close\r\n\r\n%s",
        strlen(body), body);
    write(fd, request, strlen(request));
    g_free(request);

    GString* response = g_string_new(nullptr);
    char buffer[4096];
    ssize_t length;
    while ((length = read(fd, buffer, sizeof buffer)) > 0)
        g_string_append_len(response, buffer, length);
    close(fd);

    gchar* bodyStart = strstr(response->str, "\r\n\r\n");
    gchar* result = g_strdup(bodyStart ? bodyStart + 4 : "");
    g_string_free(response, TRUE);
    g_strstrip(result);
    return result;
}

static Tab* tab_for_id(int id)
{
    return tabs ? (Tab*)g_hash_table_lookup(tabs, GINT_TO_POINTER(id)) : nullptr;
}

static Tab* active_tab(void)
{
    return tab_for_id(activeTabId);
}

static void tab_free(Tab* tab)
{
    g_free(tab->state);
    g_free(tab);
}

/* One synchronous control call: method [+ id] [+ arg1]. */
static gchar* engine_method(const char* method, int id, const char* arg1)
{
    gchar* body;
    if (id > 0 && arg1) {
        gchar* escaped = g_uri_escape_string(arg1, nullptr, FALSE);
        body = g_strdup_printf("method=%s&token=%s&id=%d&arg1=%s", method, ENGINE_TOKEN, id, escaped);
        g_free(escaped);
    } else if (id > 0)
        body = g_strdup_printf("method=%s&token=%s&id=%d", method, ENGINE_TOKEN, id);
    else if (arg1) {
        gchar* escaped = g_uri_escape_string(arg1, nullptr, FALSE);
        body = g_strdup_printf("method=%s&token=%s&arg1=%s", method, ENGINE_TOKEN, escaped);
        g_free(escaped);
    } else
        body = g_strdup_printf("method=%s&token=%s", method, ENGINE_TOKEN);
    gchar* reply = engine_post(body);
    g_free(body);
    return reply;
}

static void tab_activate(int id);
static void tab_load(int id, const char* url);
static void tab_refresh(Tab* tab);
static void tab_refresh(Tab* tab);

static int tab_create(const char* url)
{
    if (!tabs)
        tabs = g_hash_table_new_full(g_direct_hash, g_direct_equal, nullptr, (GDestroyNotify)tab_free);
    gchar* group = g_uri_escape_string(GROUP_NAME, nullptr, FALSE);
    gchar* body = g_strdup_printf("method=create&token=%s&group=%s&type=1", ENGINE_TOKEN, group);
    gchar* reply = engine_post(body);
    g_free(body);
    g_free(group);
    int id = reply ? atoi(reply) : 0;
    g_free(reply);
    if (id <= 0) {
        g_printerr("brochure: could not create an engine view\n");
        return 0;
    }
    Tab* tab = g_new0(Tab, 1);
    tab->id = id;
    g_hash_table_insert(tabs, GINT_TO_POINTER(id), tab);
    g_printerr("brochure: engine view %d\n", id);
    tab_activate(id);
    if (url && *url)
        tab_load(id, url);
    return id;
}

static void tab_load(int id, const char* url)
{
    Tab* tab = tab_for_id(id);
    if (!tab || !url || !*url)
        return;
    gchar* reply = engine_method("loadURL", id, url);
    g_printerr("brochure: loadURL %s -> %s\n", url, reply ? reply : "no reply");
    g_free(reply);
    tab_refresh(tab);
}

static void tab_activate(int id)
{
    if (!tab_for_id(id))
        return;
    activeTabId = id;
    GHashTableIter iter;
    gpointer key;
    g_hash_table_iter_init(&iter, tabs);
    while (g_hash_table_iter_next(&iter, &key, nullptr)) {
        int other = GPOINTER_TO_INT(key);
        gchar* reply = engine_method("setVisible", other, other == id ? "1" : "0");
        g_free(reply);
        if (other == id) {
            reply = engine_method("setActive", other, "1");
            g_free(reply);
        }
    }
    g_printerr("brochure: active tab %d\n", id);
}

static void tab_close(int id)
{
    if (!tab_for_id(id))
        return;
    gchar* reply = engine_method("destroy", id, nullptr);
    g_free(reply);
    g_hash_table_remove(tabs, GINT_TO_POINTER(id));
    g_printerr("brochure: closed tab %d\n", id);
    if (activeTabId == id) {
        activeTabId = 0;
        GHashTableIter iter;
        gpointer key;
        g_hash_table_iter_init(&iter, tabs);
        if (g_hash_table_iter_next(&iter, &key, nullptr))
            tab_activate(GPOINTER_TO_INT(key));
    }
}

static void engine_load_url(const char* url)
{
    int id = activeTabId;
    if (!id)
        id = tab_create(nullptr);
    if (id)
        tab_load(id, url);
}

/* Refresh the engine state of a tab. */
static void tab_refresh(Tab* tab)
{
    if (!tab)
        return;
    gchar* reply = engine_method("getState", tab->id, nullptr);
    if (reply) {
        g_free(tab->state);
        tab->state = reply;
    }
}

/* JSON helpers for the replies sent back into the chrome. */
static void append_json_string(GString* out, const char* text)
{
    g_string_append_c(out, '"');
    for (const unsigned char* p = (const unsigned char*)(text ? text : ""); p && *p; ++p) {
        switch (*p) {
        case '"': g_string_append(out, "\\\""); break;
        case '\\': g_string_append(out, "\\\\"); break;
        case '\n': g_string_append(out, "\\n"); break;
        case '\r': g_string_append(out, "\\r"); break;
        case '\t': g_string_append(out, "\\t"); break;
        default:
            if (*p < 0x20)
                g_string_append_printf(out, "\\u%04x", *p);
            else
                g_string_append_c(out, (char)*p);
        }
    }
    g_string_append_c(out, '"');
}

static gchar* tab_json(Tab* tab)
{
    GString* out = g_string_new("{");
    g_string_append_printf(out, "\"id\":%d,\"active\":%s,\"state\":",
        tab->id, tab->id == activeTabId ? "true" : "false");
    g_string_append(out, tab->state ? tab->state : "null");
    g_string_append_c(out, '}');
    return g_string_free(out, FALSE);
}

static void reply_json(const gchar* kind, const gchar* json)
{
    if (!chromeView)
        return;
    gchar* script = g_strdup_printf("window.brochureReply && window.brochureReply('%s', %s);",
        kind, json);
    webkit_web_view_evaluate_javascript(chromeView, script, -1, nullptr, nullptr, nullptr, nullptr, nullptr);
    g_free(script);
}

static const char* mime_for_path(const char* path)
{
    const char* extension = strrchr(path, '.');
    if (!extension)
        return "application/octet-stream";
    if (!g_strcmp0(extension, ".html")) return "text/html";
    if (!g_strcmp0(extension, ".css")) return "text/css";
    if (!g_strcmp0(extension, ".js")) return "text/javascript";
    if (!g_strcmp0(extension, ".json")) return "application/json";
    if (!g_strcmp0(extension, ".png")) return "image/png";
    if (!g_strcmp0(extension, ".svg")) return "image/svg+xml";
    return "application/octet-stream";
}

static void scheme_request(WebKitURISchemeRequest* request, gpointer)
{
    g_printerr("brochure: scheme request %s\n", webkit_uri_scheme_request_get_uri(request));
    const char* path = webkit_uri_scheme_request_get_path(request);
    while (path && *path == '/')
        ++path;
    if (!path || !*path)
        path = "index.html";
    gchar* file = g_build_filename(chromeRoot, path, nullptr);
    gchar* contents = nullptr;
    gsize length = 0;
    GError* error = nullptr;
    if (!g_file_get_contents(file, &contents, &length, &error)) {
        webkit_uri_scheme_request_finish_error(request, error);
        g_free(file);
        return;
    }
    GInputStream* stream = g_memory_input_stream_new_from_data(contents, (gssize)length, g_free);
    g_printerr("brochure: scheme serving %s (%zu bytes, %s)\n", path, length, mime_for_path(path));
    WebKitURISchemeResponse* response = webkit_uri_scheme_response_new(stream, (gint64)length);
    webkit_uri_scheme_response_set_content_type(response, mime_for_path(path));
    SoupMessageHeaders* headers = soup_message_headers_new(SOUP_MESSAGE_HEADERS_RESPONSE);
    soup_message_headers_append(headers, "Access-Control-Allow-Origin", "*");
    // transfer full: the response takes ownership of the headers.
    webkit_uri_scheme_response_set_http_headers(response, headers);
    webkit_uri_scheme_request_finish_with_response(request, response);
    g_object_unref(response);
    g_object_unref(stream);
    g_free(file);

}

static gchar* message_arg(JSCValue* value, guint index)
{
    JSCValue* args = jsc_value_object_get_property(value, "args");
    if (!args || !jsc_value_is_array(args))
        return nullptr;
    JSCValue* item = jsc_value_object_get_property_at_index(args, index);
    if (!item || jsc_value_is_undefined(item) || jsc_value_is_null(item))
        return nullptr;
    return jsc_value_to_string(item);
}

static int message_int_arg(JSCValue* value, guint index)
{
    gchar* text = message_arg(value, index);
    int result = text ? atoi(text) : 0;
    g_free(text);
    return result;
}

static void tab_action(int id, const char* method)
{
    if (!tab_for_id(id))
        return;
    gchar* reply = engine_method(method, id, nullptr);
    g_printerr("brochure: tab %d %s -> %s\n", id, method, reply ? reply : "no reply");
    g_free(reply);
}

static void script_message(WebKitUserContentManager*, JSCValue* value, gpointer)
{
    if (!jsc_value_is_object(value))
        return;
    JSCValue* methodValue = jsc_value_object_get_property(value, "method");
    gchar* method = methodValue ? jsc_value_to_string(methodValue) : nullptr;
    if (!method)
        return;

    if (!g_strcmp0(method, "createTab")) {
        gchar* url = message_arg(value, 0);
        int id = tab_create(url);
        g_free(url);
        Tab* tab = tab_for_id(id);
        gchar* json = tab ? tab_json(tab) : g_strdup("null");
        reply_json("tabCreated", json);
        g_free(json);
    } else if (!g_strcmp0(method, "closeTab")) {
        tab_close(message_int_arg(value, 0));
    } else if (!g_strcmp0(method, "activateTab")) {
        tab_activate(message_int_arg(value, 0));
    } else if (!g_strcmp0(method, "loadURL")) {
        // [url] targets the active tab (creating one if needed);
        // [id, url] targets a specific tab.
        gchar* first = message_arg(value, 0);
        gchar* second = message_arg(value, 1);
        if (second) {
            tab_load(atoi(first), second);
        } else if (first) {
            int id = activeTabId;
            if (!id)
                id = tab_create(nullptr);
            tab_load(id, first);
        }
        g_free(first);
        g_free(second);
    } else if (!g_strcmp0(method, "goBack") || !g_strcmp0(method, "goForward")
        || !g_strcmp0(method, "reload") || !g_strcmp0(method, "stop")) {
        tab_action(message_int_arg(value, 0), method);
    } else if (!g_strcmp0(method, "find")) {
        // args: [text, forward]
        int id = activeTabId;
        gchar* text = message_arg(value, 0);
        gchar* direction = message_arg(value, 1);
        if (id && text) {
            gchar* escaped = g_uri_escape_string(text, nullptr, FALSE);
            gchar* body = g_strdup_printf(
                "method=findString&token=%s&id=%d&arg1=%s&arg2=%s",
                ENGINE_TOKEN, id, escaped, (direction && atoi(direction)) ? "1" : "0");
            gchar* reply = engine_post(body);
            g_printerr("brochure: find %s -> %s\n", text, reply ? reply : "no reply");
            g_free(reply);
            g_free(body);
            g_free(escaped);
        }
        g_free(text);
        g_free(direction);
    } else if (!g_strcmp0(method, "listTabs")) {
        GString* out = g_string_new("[");
        if (tabs) {
            GHashTableIter iter;
            gpointer key;
            gboolean first = TRUE;
            g_hash_table_iter_init(&iter, tabs);
            while (g_hash_table_iter_next(&iter, &key, nullptr)) {
                Tab* tab = (Tab*)g_hash_table_lookup(tabs, key);
                tab_refresh(tab);
                if (!first)
                    g_string_append_c(out, ',');
                first = FALSE;
                gchar* item = tab_json(tab);
                g_string_append(out, item);
                g_free(item);
            }
        }
        g_string_append_c(out, ']');
        gchar* json = g_string_free(out, FALSE);
        reply_json("tabList", json);
        g_free(json);
    } else if (!g_strcmp0(method, "getTab")) {
        Tab* tab = tab_for_id(message_int_arg(value, 0));
        if (tab)
            tab_refresh(tab);
        gchar* json = tab ? tab_json(tab) : g_strdup("null");
        reply_json("tabState", json);
        g_free(json);
    } else if (!g_strcmp0(method, "ping")) {
        JSCValue* args = jsc_value_object_get_property(value, "args");
        gchar* json = args ? jsc_value_to_json(args, 0) : g_strdup("[]");
        gchar* script = g_strdup_printf(
            "window.brochureReply && window.brochureReply('pong', %s);", json);
        webkit_web_view_evaluate_javascript(chromeView, script, -1, nullptr, nullptr, nullptr, nullptr, nullptr);
        g_printerr("brochure: ping -> %s\n", script);
        g_free(script);
        g_free(json);
    }
    g_free(method);
}

static gpointer input_thread(gpointer)
{
    if (bps_initialize() != BPS_SUCCESS)
        return nullptr;
    int sessionZOrder = 1;
    screen_session_t touchSession = nullptr;
    if (screen_create_session_type(&touchSession, screenContext, SCREEN_EVENT_MTOUCH_TOUCH) == 0) {
        screen_set_session_property_iv(touchSession, SCREEN_PROPERTY_ZORDER, &sessionZOrder);
        screen_flush_context(screenContext, 0);
    }
    if (screen_request_events(screenContext) != BPS_SUCCESS)
        return nullptr;

    int udp = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in destination;
    memset(&destination, 0, sizeof destination);
    destination.sin_family = AF_INET;
    destination.sin_port = htons(INPUT_PORT);
    destination.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    const int screenDomain = screen_get_domain();
    for (;;) {
        bps_event_t* event = nullptr;
        if (bps_get_event(&event, -1) != BPS_SUCCESS || !event)
            continue;
        if (bps_event_get_domain(event) != screenDomain
            || bps_event_get_code(event) != BPS_SCREEN_EVENT)
            continue;
        screen_event_t screenEvent = screen_event_get_event(event);
        int type = 0;
        screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_TYPE, &type);
        if (type != SCREEN_EVENT_MTOUCH_TOUCH && type != SCREEN_EVENT_MTOUCH_MOVE
            && type != SCREEN_EVENT_MTOUCH_RELEASE)
            continue;
        int position[2] = { 0, 0 };
        int touchId = 0;
        screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_POSITION, position);
        screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_TOUCH_ID, &touchId);
        int kind = type == SCREEN_EVENT_MTOUCH_TOUCH ? 0
            : (type == SCREEN_EVENT_MTOUCH_MOVE ? 1 : 2);
        char packet[96];
        int length = snprintf(packet, sizeof packet, "T %d %d %d %d",
            kind, touchId, position[0], position[1]);
        if (udp >= 0 && length > 0)
            sendto(udp, packet, (size_t)length, 0,
                (struct sockaddr*)&destination, sizeof destination);
    }
}

static void eval_finished(GObject* source, GAsyncResult* result, gpointer)
{
    GError* error = nullptr;
    JSCValue* value = webkit_web_view_evaluate_javascript_finish(WEBKIT_WEB_VIEW(source), result, &error);
    gchar* text = value ? jsc_value_to_string(value) : g_strdup("(none)");
    g_printerr("brochure: eval -> %s%s%s\n", text,
        error ? " error: " : "", error ? error->message : "");
    g_free(text);
    g_clear_error(&error);
    if (value)
        g_object_unref(value);
}

static gboolean auto_test_final(gpointer)
{
    const char* probe =
        "JSON.stringify({tabs: window.__tabs || null,"
        "tabbar: document.documentElement.dataset.tabbar || null,"
        "newtab: document.documentElement.dataset.newtab || null,"
        "overflow: document.documentElement.dataset.overflow || null,"
        "find: document.documentElement.dataset.find || null,"
        "screen: document.documentElement.dataset.screen || null,"
        "importError: document.documentElement.dataset.importerror || null,"
        "imports: document.documentElement.dataset.imports || null,"
        "reload: !!document.getElementById('reload'),"
        "security: !!document.getElementById('security'),"
        "progress: !!document.getElementById('progress'),"
        "opened: document.documentElement.dataset.opened || null,"
        "screenCount: document.querySelectorAll('.screen').length})";
    webkit_web_view_evaluate_javascript(chromeView, probe, -1, nullptr, nullptr, nullptr, eval_finished, nullptr);
    return G_SOURCE_REMOVE;
}

static gboolean auto_test_reply(gpointer)
{
    const char* probe = "JSON.stringify({reply: window.__reply || null, tabs: window.__tabs || null})";
    webkit_web_view_evaluate_javascript(chromeView, probe, -1, nullptr, nullptr, nullptr, eval_finished, nullptr);

    // Drive the tabbar UI: select the first non-active tab row, then ask for
    // the fresh tab list.
    const char* switchTab =
        "const row = document.querySelector('.tab-row:not(.selected)');"
        "if (row) row.click();"
        "document.getElementById('overflow-button').click();"
        "const findItem = document.querySelector('#overflow-menu [data-action=\\\"find\\\"]');"
        "if (findItem) findItem.click();"
        "document.getElementById('find-input').value = 'Example';"
        "document.getElementById('find-next').click();"
        "import('./js/screens.js').then((s) => s.open('history'), (e) => { document.documentElement.dataset.importerror = String(e); });"
        "window.webkit.messageHandlers.brochure.postMessage({method:'listTabs'});"
        "import('./js/screens.js').then((s) => s.open('history')).then("
        "  () => { document.documentElement.dataset.opened = 'ok'; },"
        "  (e) => { document.documentElement.dataset.opened = String(e); });"
        "0;";
    webkit_web_view_evaluate_javascript(chromeView, switchTab, -1, nullptr, nullptr, nullptr, eval_finished, nullptr);
    g_timeout_add(2500, auto_test_final, nullptr);

    // Engine client check: what does the active tab report after the load?
    Tab* tab = active_tab();
    if (tab) {
        tab_refresh(tab);
        g_printerr("brochure: engine tab %d state -> %s\n", tab->id, tab->state ? tab->state : "null");
    }
    return G_SOURCE_REMOVE;
}

static gboolean auto_test(gpointer)
{
    const char* probe =
        "JSON.stringify({bridge: document.documentElement.dataset.bridge || null,"
        "inlineModule: document.documentElement.dataset.inlineModule || null,"
        "classic: window.__classic || null,"
        "contentType: document.contentType,"
        "href: location.href,"
        "hasUrl: !!document.getElementById('url'),"
        "readyState: document.readyState,"
        "webkit: !!window.webkit,"
        "errors: window.__errors || [],"
        "handlers: (window.webkit && window.webkit.messageHandlers)"
        " ? Object.keys(window.webkit.messageHandlers) : []})";
    webkit_web_view_evaluate_javascript(chromeView, probe, -1, nullptr, nullptr, nullptr, eval_finished, nullptr);

    const char* script =
        "const i=document.getElementById('url');"
        "i.value='https://example.com/';"
        "document.getElementById('go').click();"
        "document.getElementById('tabs-button').click();"
        "window.webkit.messageHandlers.brochure.postMessage({method:'createTab', args:['https://example.org/']});"
        "window.webkit.messageHandlers.brochure.postMessage({method:'ping', args:['roundtrip', 42]});"
        "import('./js/tabs.js').then((t) => {"
        "  const list = t.all();"
        "  if (list.length > 1) { t.activate(list[0].id); t.close(list[1].id); }"
        "}); 0";
    webkit_web_view_evaluate_javascript(chromeView, script, -1, nullptr, nullptr, nullptr, nullptr, nullptr);
    g_timeout_add(3000, auto_test_reply, nullptr);
    g_printerr("brochure: auto test submitted\n");
    return G_SOURCE_REMOVE;
}

static gboolean create_app_window(void)
{
    if (screen_create_context(&screenContext, SCREEN_APPLICATION_CONTEXT) != 0)
        return FALSE;
    if (screen_create_window_type(&appWindow, screenContext, SCREEN_APPLICATION_WINDOW) != 0)
        return FALSE;
    if (screen_create_window_group(appWindow, GROUP_NAME) != 0)
        g_printerr("brochure: group create failed: %s\n", strerror(errno));
    int size[2] = { 720, 720 };
    int format = SCREEN_FORMAT_RGBA8888;
    int usage = SCREEN_USAGE_WRITE;
    int zorder = 0;
    screen_set_window_property_iv(appWindow, SCREEN_PROPERTY_SIZE, size);
    screen_set_window_property_iv(appWindow, SCREEN_PROPERTY_FORMAT, &format);
    screen_set_window_property_iv(appWindow, SCREEN_PROPERTY_USAGE, &usage);
    screen_set_window_property_iv(appWindow, SCREEN_PROPERTY_ZORDER, &zorder);
    screen_create_window_buffers(appWindow, 1);
    int visible = 1;
    screen_set_window_property_iv(appWindow, SCREEN_PROPERTY_VISIBLE, &visible);
    return TRUE;
}

int main(int argc, char** argv)
{
    g_set_prgname("brochure");

    const char* root = g_getenv("BROCHURE_CHROME_ROOT");
    if (root && *root)
        g_strlcpy(chromeRoot, root, sizeof chromeRoot);
    else {
        gchar* cwd = g_get_current_dir();
        g_strlcpy(chromeRoot, cwd, sizeof chromeRoot);
        g_strlcat(chromeRoot, "/chrome", sizeof chromeRoot);
        g_free(cwd);
    }

    if (!create_app_window()) {
        g_printerr("brochure: could not create the application window\n");
        return 1;
    }

    GError* error = nullptr;
    WPEDisplay* display = wpe_display_bb10_new(GROUP_NAME, nullptr, &error);
    if (!display) {
        g_printerr("brochure: no WPE display: %s\n", error ? error->message : "unknown");
        return 1;
    }

    // Views from a previous shell process may still exist in the engine;
    // the engine's view ids restart, so clear them before the first create.
    tabs = g_hash_table_new_full(g_direct_hash, g_direct_equal, nullptr, (GDestroyNotify)tab_free);
    gchar* resetReply = engine_method("reset", 0, nullptr);
    g_printerr("brochure: engine reset -> %s\n", resetReply ? resetReply : "no reply");
    g_free(resetReply);

    WebKitWebContext* context = webkit_web_context_get_default();
    webkit_web_context_register_uri_scheme(context, "brochure", scheme_request, nullptr, nullptr);
    WebKitSecurityManager* security = webkit_web_context_get_security_manager(context);
    webkit_security_manager_register_uri_scheme_as_local(security, "brochure");
    webkit_security_manager_register_uri_scheme_as_secure(security, "brochure");
    webkit_security_manager_register_uri_scheme_as_cors_enabled(security, "brochure");

    WebKitUserContentManager* manager = webkit_user_content_manager_new();
    g_signal_connect(manager, "script-message-received::brochure", G_CALLBACK(script_message), nullptr);
    g_printerr("brochure: register handler -> %d\n", webkit_user_content_manager_register_script_message_handler(manager, "brochure", nullptr));

    WebKitSettings* settings = webkit_settings_new();
    webkit_settings_set_enable_write_console_messages_to_stdout(settings, TRUE);
    g_printerr("brochure: javascript enabled before = %d\n", webkit_settings_get_enable_javascript(settings));
    webkit_settings_set_enable_javascript(settings, TRUE);
    chromeView = WEBKIT_WEB_VIEW(g_object_new(WEBKIT_TYPE_WEB_VIEW,
        "display", display,
        "web-context", context,
        "user-content-manager", manager,
        "settings", settings,
        nullptr));
    g_object_unref(settings);
    g_printerr("brochure: view manager == ours: %d\n",
        webkit_web_view_get_user_content_manager(chromeView) == manager);
    g_object_unref(manager);

    g_signal_connect(chromeView, "load-failed", G_CALLBACK(+[](WebKitWebView*, WebKitLoadEvent, const char* uri, GError* error, gpointer) -> gboolean {
        g_printerr("brochure: load failed %s: %s\n", uri, error->message);
        return FALSE;
    }), nullptr);
    g_signal_connect(chromeView, "load-changed", G_CALLBACK(+[](WebKitWebView*, WebKitLoadEvent event, gpointer) {
        g_printerr("brochure: load-changed %d\n", (int)event);
    }), nullptr);
    g_signal_connect(chromeView, "decide-policy", G_CALLBACK(+[](WebKitWebView*, WebKitPolicyDecision* decision, WebKitPolicyDecisionType type, gpointer) -> gboolean {
        g_printerr("brochure: decide-policy type=%d navigation=%d response=%d",
            (int)type, WEBKIT_IS_NAVIGATION_POLICY_DECISION(decision), WEBKIT_IS_RESPONSE_POLICY_DECISION(decision));
        if (WEBKIT_IS_NAVIGATION_POLICY_DECISION(decision)) {
            WebKitNavigationAction* action = webkit_navigation_policy_decision_get_navigation_action(WEBKIT_NAVIGATION_POLICY_DECISION(decision));
            g_printerr(" navType=%d uri=%s", (int)webkit_navigation_action_get_navigation_type(action),
                webkit_uri_request_get_uri(webkit_navigation_action_get_request(action)));
        }
        g_printerr("\n");
        return FALSE;
    }), nullptr);
    g_signal_connect(chromeView, "web-process-terminated", G_CALLBACK(+[](WebKitWebView*, WebKitWebProcessTerminationReason reason, gpointer) {
        g_printerr("brochure: web-process-terminated reason=%d\n", (int)reason);
    }), nullptr);
    const char* testHtml = g_getenv("BROCHURE_TEST_HTML");
    const char* startUri = g_getenv("BROCHURE_START_URI");
    if (testHtml && *testHtml)
        webkit_web_view_load_html(chromeView, testHtml, nullptr);
    else
        webkit_web_view_load_uri(chromeView, startUri && *startUri ? startUri : "brochure://chrome/index.html");

    if (g_getenv("BROCHURE_AUTOTEST"))
        g_timeout_add_seconds(4, auto_test, nullptr);

    // Live state for the chrome while a page loads (progress, title, back/forward).
    g_timeout_add(500, +[](gpointer) -> gboolean {
        Tab* tab = active_tab();
        if (tab) {
            tab_refresh(tab);
            gchar* json = tab_json(tab);
            reply_json("tabState", json);
            g_free(json);
        }
        return G_SOURCE_CONTINUE;
    }, nullptr);

    GMainLoop* loop = g_main_loop_new(nullptr, FALSE);
    g_unix_signal_add(SIGTERM, +[](gpointer userData) -> gboolean {
        g_main_loop_quit((GMainLoop*)userData);
        return G_SOURCE_REMOVE;
    }, loop);
    g_unix_signal_add(SIGINT, +[](gpointer userData) -> gboolean {
        g_main_loop_quit((GMainLoop*)userData);
        return G_SOURCE_REMOVE;
    }, loop);

    pthread_t thread;
    pthread_create(&thread, nullptr, input_thread, nullptr);

    g_main_loop_run(loop);
    g_main_loop_unref(loop);
    return 0;
}
