/*
 * BB10 headless WebView engine service.
 *
 * One process owns WPE WebKit (BB10 virtual screen, Skia CPU raster) and exposes:
 *   - a synchronous HTTP control/state API on 127.0.0.1 (POST /call, GET /state)
 *   - an asynchronous WebSocket event stream on /events
 *
 * The Browser10 shell uses synchronous XHR for control/state and a WebSocket
 * for engine -> shell events.  Every view has an integer id; ids are stable for
 * the lifetime of the service process.
 *
 * The service is intentionally headless: it creates a virtual screen and a
 * 60 Hz vblank source, but no Screen context or on-screen window.  The Screen
 * window path remains in the WPE backend for embedding later.
 */
#include <gio/gio.h>
#include <glib-unix.h>
#include <jsc/jsc.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <signal.h>
#include <unistd.h>
#include <libsoup/soup.h>
#include <png.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <wpe/bb10/wpe-bb10.h>
#include <wpe/webkit.h>

#include <screen/screen.h>
#include <bps/bps.h>
#include <bps/screen.h>
#include <bps/virtualkeyboard.h>

#define UNUSED_PARAM(x) (void)(x)

typedef struct {
    guint id;
    WebKitWebView* webView;
    WPEView* wpeView;
    WPEDisplay* display;        /* per-view display created with the group */
    int x;
    int y;
    int width;
    int height;
    gboolean visible;
    gboolean focused;
    gboolean propertyEventsAll;
    gboolean webEventsAll;
    GHashTable* propertyEvents; /* names such as "Title", "LoadProgress" */
    GHashTable* webEvents;      /* names such as "DocumentLoadFinished" */
    char* groupName;
    char* lastURL;              /* last requested navigation (reload after a crash) */
    char* pendingURL;           /* navigation deferred until stop completes */
    guint pendingTimeout;
    guint pendingSettle;
    double devicePixelRatio;
    gboolean touchSessionActive;
    gboolean inputNotifications;
    gboolean canFocusOffscreen;
    gboolean keyboardOnFocus;
    gboolean inputFocused;      /* editable element has focus in the page */
    char* contextLinkURI;
    char* contextImageURI;
    char* findText;
    guint findIndex;
    guint findMatches;
    int pointerButtons;
    double pointerX;
    double pointerY;
    gboolean pointerValid;
    gboolean navigationQueued;
    gboolean stalled;           /* load reported finished but WebKit still pending */
    double lastProgress;        /* stall watchdog */
    gint64 progressSince;
    gboolean watchdogArmed;
    gboolean touchActive;
    double lastTouchX;
    double lastTouchY;
    gboolean touchMoved;
    double touchStartX;
    double touchStartY;
    gint64 touchLastTime;
    double touchVelocityX;
    double touchVelocityY;
    guint touchFlingTimer;
    double touchFlingVX;
    double touchFlingVY;
    gint64 touchFlingLastTime;
    struct {
        gboolean active;
        guint32 id;
        double x;
        double y;
        double startX;
        double startY;
    } touches[5];
    guint longPressTimer;
    gboolean longPressFired;
    gboolean pinchActive;
    double pinchStartDistance;
    double pinchStartMagnification;
} ServiceView;

typedef struct {
    SoupServer* server;
    WPEDisplay* display;
    WebKitSettings* settings;
    GHashTable* views; /* guint -> ServiceView* */
    GList* clients;    /* SoupWebsocketConnection* */
    guint nextViewID;
    guint nextJSResultID;
    char* token;
    GHashTable* warnedMethods; /* unknown method names already logged */
    char* pendingPopupURL;     /* URL for the next shell-created popup view */
    gint64 lastTerminate;      /* cooldown for web-process restarts */
    gboolean suspended;        /* app is backgrounded/locked; views unmapped */
    gboolean seenForeground;   /* wait for first foreground before suspend */
} Service;

static Service* service;
static GMainLoop* loop;

static gboolean app_suspended(void)
{
    return service && service->suspended;
}
static ServiceView* hostUIView;
static pid_t expectedParent;

typedef struct {
    guint id;
    WebKitDownload* download;
    guint viewID;
    char* filename;
    char* tempPath;
    char* finalPath;
    guint64 totalSize;
    gboolean done;
} Download;

static GHashTable* downloads;
static guint nextDownloadID;

/* The shared WebProcess stalls if several views start a navigation in the
 * same turn.  Serialize initial navigations: one active navigation at a time,
 * the rest wait until the active document commits or finishes. */
static GQueue* navigationQueue;
static guint activeNavigationView;
static GHashTable* viewInputs;

typedef struct {
    screen_context_t context;
    guint viewID;
    gint stop; /* set by the main thread; the input thread frees the struct */
} ViewInputContext;
/* Restarting the WebProcess kills every view and reloads them, which is a
 * large page-I/O burst.  It is opt-in because two kernel resets on BB10 were
 * associated with that churn. */
static gboolean autoRestartWebProcess;

typedef struct {
    guint handle;
    guint viewID;
    guint timeout;
    WebKitScriptDialog* dialog;
    char* text;
} PendingDialog;

static PendingDialog* pendingDialog;
static guint nextDialogHandle;

static void json_append_escaped(GString* out, const char* text)
{
    if (!text) {
        g_string_append(out, "null");
        return;
    }

    g_string_append_c(out, '"');
    for (const unsigned char* p = (const unsigned char*)text; *p; ++p) {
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

static gboolean token_is_valid(const char* token)
{
    if (!service->token || !*service->token)
        return TRUE;
    return token && strcmp(token, service->token) == 0;
}

static const char* token_from_query(const char* query)
{
    if (!query || !*query)
        return NULL;

    GHashTable* params = g_uri_parse_params(query, -1, "&", G_URI_PARAMS_WWW_FORM, NULL);
    if (!params)
        return NULL;

    /* The returned value lives in the hash table; copy it into a static
     * buffer so callers do not have to manage the table. */
    static char token[256];
    token[0] = '\0';
    const char* value = (const char*)g_hash_table_lookup(params, "token");
    if (value)
        g_strlcpy(token, value, sizeof token);
    g_hash_table_unref(params);
    return token[0] ? token : NULL;
}

static void send_to_clients(const char* text)
{
    for (GList* item = service->clients; item; item = item->next)
        soup_websocket_connection_send_text(SOUP_WEBSOCKET_CONNECTION(item->data), text);
}

static void emit_event(guint viewID, const char* name, const char* valueJSON)
{
    GString* message = g_string_new(NULL);
    g_string_append(message, "{\"event\":");
    json_append_escaped(message, name);
    g_string_append_printf(message, ",\"id\":%u,\"value\":%s}", viewID, valueJSON ? valueJSON : "null");
    send_to_clients(message->str);

    /* The UI view lives in this process; deliver events through the native
     * bridge instead of a loopback WebSocket. */
    if (hostUIView && hostUIView->webView) {
        GString* script = g_string_new("window.LuminaEvents&&window.LuminaEvents.dispatch(");
        g_string_append(script, message->str);
        g_string_append(script, ");");
        webkit_web_view_evaluate_javascript(hostUIView->webView, script->str, -1,
            NULL, NULL, NULL, NULL, NULL);
        g_string_free(script, TRUE);
    }
    g_string_free(message, TRUE);
}

static const char* property_event_name(const char* name)
{
    if (!strcmp(name, "CanGoBack")) return "PropertyCanGoBackEvent";
    if (!strcmp(name, "CanGoForward")) return "PropertyCanGoForwardEvent";
    if (!strcmp(name, "LoadProgress")) return "PropertyLoadProgressEvent";
    if (!strcmp(name, "Location")) return "PropertyLocationEvent";
    if (!strcmp(name, "Title")) return "PropertyTitleEvent";
    if (!strcmp(name, "Viewport")) return "PropertyViewportEvent";
    if (!strcmp(name, "Visible")) return "PropertyVisibleEvent";
    if (!strcmp(name, "SecurityInfo")) return "PropertySecurityInfoEvent";
    if (!strcmp(name, "Favicon")) return "PropertyFaviconEvent";
    if (!strcmp(name, "CurrentContext")) return "PropertyCurrentContextEvent";
    return NULL;
}

static gboolean view_property_enabled(ServiceView* view, const char* name)
{
    if (view->propertyEventsAll)
        return TRUE;
    if (!view->propertyEvents)
        return FALSE;
    if (g_hash_table_contains(view->propertyEvents, name))
        return TRUE;

    const char* eventName = property_event_name(name);
    return eventName && g_hash_table_contains(view->propertyEvents, eventName);
}

static gboolean view_web_enabled(ServiceView* view, const char* name)
{
    if (view->webEventsAll)
        return TRUE;
    return view->webEvents && g_hash_table_contains(view->webEvents, name);
}

static void emit_property_event(ServiceView* view, const char* name, const char* valueJSON)
{
    if (view_property_enabled(view, name))
        emit_event(view->id, property_event_name(name), valueJSON);
}

static void emit_web_event(ServiceView* view, const char* name, const char* valueJSON)
{
    if (view_web_enabled(view, name))
        emit_event(view->id, name, valueJSON);
}

static void persist_direct_geometry(ServiceView* view)
{
    if (!view || !view->groupName || !*view->groupName)
        return;
    gchar* name = g_strdup_printf("bb10-direct-geometry-%s.txt", view->groupName);
    gchar* path = g_build_filename(g_get_tmp_dir(), name, NULL);
    gchar* text = g_strdup_printf("%d %d %d %d %d\n", view->x, view->y,
        view->width, view->height, view->visible ? 1 : 0);
    g_file_set_contents(path, text, -1, NULL);
    g_free(text);
    g_free(path);
    g_free(name);
}

static ServiceView* view_for_id(const char* idString)
{
    if (!idString)
        return NULL;
    guint id = (guint)g_ascii_strtoull(idString, NULL, 10);
    return static_cast<ServiceView*>(g_hash_table_lookup(service->views, GUINT_TO_POINTER(id)));
}

static ServiceView* view_for_back(void)
{
    ServiceView* target = NULL;
    GHashTableIter iter;
    gpointer key, value;
    g_hash_table_iter_init(&iter, service->views);
    while (g_hash_table_iter_next(&iter, &key, &value)) {
        ServiceView* view = (ServiceView*)value;
        if (view->webView && view->visible && webkit_web_view_can_go_back(view->webView)
            && (!target || view->id > target->id))
            target = view;
    }
    return target;
}

static WPEModifiers wpe_modifiers_from_screen(int modifiers);

static gboolean view_local_point(ServiceView* view, double* x, double* y)
{
    if (!view || !view->wpeView)
        return FALSE;
    WPEToplevel* toplevel = wpe_view_get_toplevel(view->wpeView);
    if (!toplevel || !WPE_IS_TOPLEVEL_BB10(toplevel))
        return FALSE;
    screen_window_t window = (screen_window_t)wpe_toplevel_bb10_get_window(toplevel);
    int position[2] = { view->x, view->y };
    if (window)
        screen_get_window_property_iv(window, SCREEN_PROPERTY_POSITION, position);
    *x -= position[0];
    *y -= position[1];
    return *x >= 0 && *y >= 0 && *x <= view->width && *y <= view->height;
}

typedef struct {
    guint viewID;
    double x;
    double y;
    int buttons;
    int modifiers;
} PointerDispatch;

static void dispatch_pointer(ServiceView* view, double x, double y, int buttons, int modifiers);

static gboolean dispatch_pointer_cb(gpointer userData)
{
    PointerDispatch* pointer = (PointerDispatch*)userData;
    ServiceView* view = (ServiceView*)g_hash_table_lookup(service->views,
        GUINT_TO_POINTER(pointer->viewID));
    if (view && view->visible) {
        double x = pointer->x;
        double y = pointer->y;
        if (view_local_point(view, &x, &y))
            dispatch_pointer(view, x, y, pointer->buttons, pointer->modifiers);
    }
    g_free(pointer);
    return G_SOURCE_REMOVE;
}

static void dispatch_pointer(ServiceView* view, double x, double y, int buttons, int modifiers)
{
    if (!view || !view->wpeView)
        return;
    WPEModifiers mods = wpe_modifiers_from_screen(modifiers);
    guint32 time = (guint32)(g_get_monotonic_time() / 1000);
    if (!view->pointerValid) {
        view->pointerX = x;
        view->pointerY = y;
        view->pointerButtons = buttons;
        view->pointerValid = TRUE;
        WPEEvent* move = wpe_event_pointer_move_new(WPE_EVENT_POINTER_MOVE, view->wpeView,
            WPE_INPUT_SOURCE_MOUSE, time, mods, x, y, 0, 0);
        if (move) {
            wpe_view_event(view->wpeView, move);
            wpe_event_unref(move);
        }
        return;
    }

    double dx = x - view->pointerX;
    double dy = y - view->pointerY;
    if (dx != 0 || dy != 0) {
        WPEEvent* move = wpe_event_pointer_move_new(WPE_EVENT_POINTER_MOVE, view->wpeView,
            WPE_INPUT_SOURCE_MOUSE, time, mods, x, y, dx, dy);
        if (move) {
            wpe_view_event(view->wpeView, move);
            wpe_event_unref(move);
        }
    }
    int changed = buttons ^ view->pointerButtons;
    static const int screenButtons[3] = {
        SCREEN_LEFT_MOUSE_BUTTON, SCREEN_MIDDLE_MOUSE_BUTTON, SCREEN_RIGHT_MOUSE_BUTTON
    };
    static const guint wpeButtons[3] = {
        WPE_BUTTON_PRIMARY, WPE_BUTTON_MIDDLE, WPE_BUTTON_SECONDARY
    };
    for (int i = 0; i < 3; ++i) {
        if (!(changed & screenButtons[i]))
            continue;
        gboolean pressed = (buttons & screenButtons[i]) != 0;
        if (pressed)
            wpe_view_focus_in(view->wpeView);
        WPEEvent* event = wpe_event_pointer_button_new(
            pressed ? WPE_EVENT_POINTER_DOWN : WPE_EVENT_POINTER_UP,
            view->wpeView, WPE_INPUT_SOURCE_MOUSE, time, mods,
            wpeButtons[i], x, y, 1);
        if (event) {
            wpe_view_event(view->wpeView, event);
            wpe_event_unref(event);
        }
    }
    view->pointerX = x;
    view->pointerY = y;
    view->pointerButtons = buttons;
}

static gboolean repaint_view_idle(gpointer userData)
{
    ServiceView* view = (ServiceView*)g_hash_table_lookup(service->views, userData);
    if (view && view->wpeView && view->visible) {
        wpe_view_resized(view->wpeView, view->width, view->height + 1);
        wpe_view_resized(view->wpeView, view->width, view->height);
    }
    return G_SOURCE_REMOVE;
}

static void dispatch_touch(ServiceView* view, int kind, guint32 sequence, double x, double y);
static void start_view_input(ServiceView* view);
static void dispatch_key(guint viewID, gboolean down, guint keycode, guint keyval, guint modifiers);
static WebKitWebView* on_create(WebKitWebView* parent, WebKitNavigationAction* action,
    gpointer userData)
{
    ServiceView* view = (ServiceView*)userData;
    WebKitURIRequest* request = webkit_navigation_action_get_request(action);
    const char* uri = request ? webkit_uri_request_get_uri(request) : "";
    g_free(service->pendingPopupURL);
    service->pendingPopupURL = g_strdup(uri ? uri : "");
    g_printerr("bb10-engine: view %u popup request %s\n", view->id, uri ? uri : "");
    GString* json = g_string_new("{\"action\":\"CREATE\",\"isPopup\":true,\"url\":");
    json_append_escaped(json, uri ? uri : "");
    g_string_append_c(json, '}');
    emit_web_event(view, "OpenWindow", json->str);
    g_string_free(json, TRUE);
    /* The shell creates the new engine view; takePopupURL() hands it this URL. */
    return NULL;
}

static void on_close_window(WebKitWebView* webView, gpointer userData)
{
    UNUSED_PARAM(webView);
    ServiceView* view = (ServiceView*)userData;
    emit_web_event(view, "CloseWindow", "null");
}

static void emit_security_info(ServiceView* view);
static void navigation_done(ServiceView* view);
static void start_pending_load(ServiceView* view);
static void enqueue_navigation(ServiceView* view);
static void set_view_active(ServiceView* view, gboolean active);
static void close_pending_dialog(PendingDialog* pending, gboolean confirmed, const char* text);

static void view_destroy(ServiceView* view)
{
    if (!view)
        return;

    g_printerr("bb10-engine: destroying view %u\n", view->id);
    ViewInputContext* input = (ViewInputContext*)g_hash_table_lookup(viewInputs,
        GUINT_TO_POINTER(view->id));
    if (input) {
        g_atomic_int_set(&input->stop, 1);
        g_hash_table_remove(viewInputs, GUINT_TO_POINTER(view->id));
    }
    view->navigationQueued = FALSE;
    navigation_done(view);
    if (pendingDialog && pendingDialog->viewID == view->id) {
        PendingDialog* pending = pendingDialog;
        pendingDialog = NULL;
        close_pending_dialog(pending, FALSE, NULL);
    }
    emit_web_event(view, "Destroyed", "null");
    g_hash_table_remove(service->views, GUINT_TO_POINTER(view->id));
    if (view->webView)
        g_object_unref(view->webView);
    g_clear_object(&view->display);
    if (view->propertyEvents)
        g_hash_table_unref(view->propertyEvents);
    if (view->webEvents)
        g_hash_table_unref(view->webEvents);
    g_free(view->groupName);
    g_free(view->contextLinkURI);
    g_free(view->contextImageURI);
    g_free(view->findText);
    g_free(view->lastURL);
    g_free(view->pendingURL);
    if (view->pendingTimeout)
        g_source_remove(view->pendingTimeout);
    if (view->touchFlingTimer)
        g_source_remove(view->touchFlingTimer);
    if (view->longPressTimer)
        g_source_remove(view->longPressTimer);
    g_free(view);
}

static void enqueue_navigation(ServiceView* view)
{
    if (!view || view->navigationQueued)
        return;
    view->navigationQueued = TRUE;
    g_queue_push_tail(navigationQueue, GUINT_TO_POINTER(view->id));
}

static void start_next_navigation(void);
static gboolean start_next_navigation_timeout(gpointer)
{
    start_next_navigation();
    return G_SOURCE_REMOVE;
}

static void navigation_done(ServiceView* view)
{
    if (!activeNavigationView || (view && activeNavigationView != view->id))
        return;
    activeNavigationView = 0;
    if (!g_queue_is_empty(navigationQueue))
        g_timeout_add(200, start_next_navigation_timeout, NULL);
}

static void start_next_navigation(void)
{
    if (activeNavigationView)
        return;
    while (!g_queue_is_empty(navigationQueue)) {
        guint id = GPOINTER_TO_UINT(g_queue_pop_head(navigationQueue));
        ServiceView* view = (ServiceView*)g_hash_table_lookup(service->views,
            GUINT_TO_POINTER(id));
        if (!view)
            continue;
        view->navigationQueued = FALSE;
        if (!view->pendingURL)
            continue;
        start_pending_load(view);
        return;
    }
}

static void start_pending_load(ServiceView* view)
{
    if (!view->pendingURL)
        return;
    activeNavigationView = view->id;
    char* url = view->pendingURL;
    view->pendingURL = NULL;
    if (view->pendingTimeout) {
        g_source_remove(view->pendingTimeout);
        view->pendingTimeout = 0;
    }
    webkit_web_view_load_uri(view->webView, url);
    g_free(url);
}

static gboolean pending_load_timeout(gpointer userData)
{
    ServiceView* view = (ServiceView*)userData;
    if (!view->pendingURL) {
        view->pendingTimeout = 0;
        return G_SOURCE_REMOVE;
    }
    if (activeNavigationView && activeNavigationView != view->id) {
        enqueue_navigation(view);
        view->pendingTimeout = 0;
        return G_SOURCE_REMOVE;
    }
    if (webkit_web_view_is_loading(view->webView)) {
        view->pendingSettle = 0;
        return G_SOURCE_CONTINUE;
    }
    /* Require two quiet ticks: loading right after the stop event still
     * wedges the shared WebProcess. */
    if (++view->pendingSettle < 3)
        return G_SOURCE_CONTINUE;
    view->pendingTimeout = 0;
    start_pending_load(view);
    return G_SOURCE_REMOVE;
}

static void queue_load(ServiceView* view, const char* url)
{
    g_free(view->lastURL);
    view->lastURL = g_strdup(url);
    if (app_suspended()) {
        /* Stock Browser does not start new navigations while locked or in
         * the background; keep the request pending until resume. */
        g_free(view->pendingURL);
        view->pendingURL = g_strdup(url);
        g_printerr("bb10-engine: view %u load deferred while suspended %s\n",
            view->id, url);
        return;
    }
    if (view->stalled) {
        /* The previous navigation never completed.  Automatic WebProcess
         * restarts are disabled: killing the shared process and reloading
         * every view is exactly the page-I/O burst that preceded two kernel
         * resets.  Keep the request pending instead. */
        g_printerr("bb10-engine: view %u load while stalled; automatic"
            " WebProcess restart is disabled\n", view->id);
        g_free(view->pendingURL);
        view->pendingURL = g_strdup(url);
        if (view->pendingTimeout)
            g_source_remove(view->pendingTimeout);
        view->pendingTimeout = 0;
        return;
    }
    if (webkit_web_view_is_loading(view->webView)) {
        /* Stopping and loading in the same turn wedges the shared
         * WebProcess (the new navigation stays at 0.1 for ever).  Stop,
         * keep the URL, and start it when the stop has finished. */
        g_free(view->pendingURL);
        view->pendingURL = g_strdup(url);
        if (view->pendingTimeout)
            g_source_remove(view->pendingTimeout);
        view->pendingSettle = 0;
        enqueue_navigation(view);
        if (activeNavigationView == view->id)
            navigation_done(view);
        view->pendingTimeout = g_timeout_add(200, pending_load_timeout, view);
        webkit_web_view_stop_loading(view->webView);
        return;
    }
    if (activeNavigationView && activeNavigationView != view->id) {
        g_free(view->pendingURL);
        view->pendingURL = g_strdup(url);
        enqueue_navigation(view);
        return;
    }
    activeNavigationView = view->id;
    webkit_web_view_load_uri(view->webView, url);
}

static gboolean app_is_foreground(void)
{
    gchar* contents = NULL;
    if (!g_file_get_contents("/pps/services/navigator/state", &contents, NULL, NULL))
        return TRUE;
    gboolean locked = strstr(contents, "isDeviceLocked::screenLocked") != NULL;
    pid_t fullscreenPid = 0;
    const char* fullscreen = strstr(contents, "fullscreen::");
    if (fullscreen)
        fullscreenPid = (pid_t)atoi(fullscreen + strlen("fullscreen::"));
    g_free(contents);
    return !locked && fullscreenPid == getpid();
}

static void set_app_suspended(gboolean suspend)
{
    if (!service || service->suspended == suspend)
        return;
    service->suspended = suspend;
    GHashTableIter iter;
    gpointer key, value;
    g_hash_table_iter_init(&iter, service->views);
    while (g_hash_table_iter_next(&iter, &key, &value)) {
        ServiceView* view = (ServiceView*)value;
        if (!view || !view->wpeView)
            continue;
        WPEToplevel* toplevel = wpe_view_get_toplevel(view->wpeView);
        if (suspend) {
            if (toplevel)
                wpe_toplevel_bb10_set_visible(toplevel, FALSE);
            /* Unmapping changes WebKit page activity state to hidden:
             * suspends compositing/animations and stops frame production. */
            wpe_view_set_visible(view->wpeView, FALSE);
            view->watchdogArmed = FALSE;
            view->progressSince = g_get_monotonic_time() / 1000;
            view->lastProgress = webkit_web_view_get_estimated_load_progress(view->webView);
            g_printerr("bb10-engine: view %u suspended (background/locked)\n", view->id);
        } else {
            /* Reset watchdog timing so a paused page is not treated as stalled. */
            view->watchdogArmed = FALSE;
            view->progressSince = g_get_monotonic_time() / 1000;
            view->lastProgress = webkit_web_view_get_estimated_load_progress(view->webView);
            wpe_view_set_visible(view->wpeView, TRUE);
            if (toplevel)
                wpe_toplevel_bb10_set_visible(toplevel, view->visible);
            if (view->visible)
                g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, repaint_view_idle,
                    GUINT_TO_POINTER(view->id), NULL);
            g_printerr("bb10-engine: view %u resumed (foreground)\n", view->id);
            if (view->pendingURL && *view->pendingURL && !view->stalled) {
                char* url = g_strdup(view->pendingURL);
                g_free(view->pendingURL);
                view->pendingURL = NULL;
                queue_load(view, url);
                g_free(url);
            }
        }
    }
}

static gboolean app_lifecycle_tick(gpointer userData)
{
    UNUSED_PARAM(userData);
    if (!service)
        return G_SOURCE_REMOVE;
    gboolean foreground = app_is_foreground();
    if (!service->seenForeground) {
        if (!foreground)
            return G_SOURCE_CONTINUE;
        service->seenForeground = TRUE;
    }
    if (foreground && service->suspended)
        set_app_suspended(FALSE);
    else if (!foreground && !service->suspended)
        set_app_suspended(TRUE);
    return G_SOURCE_CONTINUE;
}

static void on_load_changed(WebKitWebView* webView, WebKitLoadEvent event, gpointer userData)
{
    ServiceView* view = (ServiceView*)userData;
    const char* uri = webkit_web_view_get_uri(webView);
    GString* value = g_string_new(NULL);
    json_append_escaped(value, uri ? uri : "");

    switch (event) {
    case WEBKIT_LOAD_STARTED:
        view->stalled = FALSE;
        emit_web_event(view, "DocumentLoadStarted", value->str);
        break;
    case WEBKIT_LOAD_REDIRECTED:
        break;
    case WEBKIT_LOAD_COMMITTED:
        emit_web_event(view, "DocumentLoadCommitted", value->str);
        navigation_done(view);
        break;
    case WEBKIT_LOAD_FINISHED:
        emit_web_event(view, "DocumentLoadFinished", value->str);
        navigation_done(view);
        /* Force WebKit to rebuild the layer tree for the new document.  After
         * navigation on this WPE/Adreno port, a reused view can keep stale
         * layer/tile state and paint only part of the new page (e.g. a fixed
         * layer page after another page) until a resize.  A one-pixel resize
         * nudge on idle forces a fresh layout/paint without changing the
         * final 720x720 geometry. */
        if (view->visible && view->wpeView)
            g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, repaint_view_idle,
                GUINT_TO_POINTER(view->id), NULL);
        /* A queued navigation is started by pending_load_timeout() once the
         * view has settled; starting it here is too early. */
        break;
    }

    g_string_free(value, TRUE);
}

static gboolean reload_views_timeout(gpointer userData)
{
    UNUSED_PARAM(userData);
    if (!service)
        return G_SOURCE_REMOVE;
    /* Restarting the shared WebProcess blanks every view; reload them all. */
    GHashTableIter iter;
    gpointer key, value;
    g_hash_table_iter_init(&iter, service->views);
    while (g_hash_table_iter_next(&iter, &key, &value)) {
        ServiceView* view = (ServiceView*)value;
        if (view->lastURL && *view->lastURL && strcmp(view->lastURL, "about:blank") != 0)
            webkit_web_view_load_uri(view->webView, view->lastURL);
    }
    return G_SOURCE_REMOVE;
}

/* A navigation that stops making progress at the very beginning (progress
 * ~0.1, document still about:blank) means the shared WebProcess is wedged:
 * every later load in every view then hangs too.  Restart the WebProcess and
 * reload the views.  Pages that reached 0.35+ have content on screen and are
 * left alone (their last subresources may never finish). */
static gboolean watchdog_tick(gpointer userData)
{
    UNUSED_PARAM(userData);
    if (!service)
        return G_SOURCE_CONTINUE;
    if (service->suspended)
        return G_SOURCE_CONTINUE;
    /* A script dialog blocks inside the WebProcess callback while the shell
     * shows the UI; the page cannot make progress until it is answered. */
    if (pendingDialog)
        return G_SOURCE_CONTINUE;

    gint64 now = g_get_monotonic_time() / 1000;
    ServiceView* stuck = NULL;
    GHashTableIter iter;
    gpointer key, value;
    g_hash_table_iter_init(&iter, service->views);
    while (g_hash_table_iter_next(&iter, &key, &value)) {
        ServiceView* view = (ServiceView*)value;
        double progress = webkit_web_view_get_estimated_load_progress(view->webView);
        if (!webkit_web_view_is_loading(view->webView)) {
            view->lastProgress = progress;
            view->progressSince = now;
            view->watchdogArmed = TRUE;
            continue;
        }
        if (progress != view->lastProgress) {
            view->lastProgress = progress;
            view->progressSince = now;
            view->watchdogArmed = TRUE;
            continue;
        }
        if (!view->watchdogArmed)
            continue;
        if (progress > 0.35) {
            /* The page is rendered but a subresource never completes.  Do
             * NOT call stop_loading: on BB10 that wedges the WebProcess for
             * every later navigation.  Report the load as finished to the
             * shell (progress AND the finished event) and remember that the
             * next navigation must restart the process first.  This applies
             * to hidden tabs too, so their progress bars/spinners stop. */
            if (now - view->progressSince > 6000 && !view->stalled) {
                view->stalled = TRUE;
                const char* uri = webkit_web_view_get_uri(view->webView);
                emit_property_event(view, "LoadProgress", "100.0");
                GString* finished = g_string_new(NULL);
                json_append_escaped(finished, uri ? uri : "");
                emit_web_event(view, "DocumentLoadFinished", finished->str);
                g_string_free(finished, TRUE);
                navigation_done(view);
                g_printerr("bb10-engine: view %u finished at %.3f (WebKit still pending)\n",
                    view->id, progress);
                view->progressSince = now;
            }
            continue;
        }
        /* Background tabs are throttled by WebKit and often sit at 0.1;
         * terminating the shared process for them blanks the active tab. */
        if (!view->visible && !view->focused) {
            view->progressSince = now;
            continue;
        }
        if (now - view->progressSince > 12000) {
            stuck = view;
            break;
        }
    }

    if (!stuck)
        return G_SOURCE_CONTINUE;

    stuck->watchdogArmed = FALSE;
    if (now - service->lastTerminate < 20000) {
        g_printerr("bb10-engine: view %u still stalled at %.3f; restart suppressed\n",
            stuck->id, webkit_web_view_get_estimated_load_progress(stuck->webView));
        return G_SOURCE_CONTINUE;
    }
    service->lastTerminate = now;
    if (autoRestartWebProcess) {
        g_printerr("bb10-engine: view %u (%s) stalled at %.3f; restarting web process\n",
            stuck->id, stuck->lastURL ? stuck->lastURL : "",
            webkit_web_view_get_estimated_load_progress(stuck->webView));
        webkit_web_view_terminate_web_process(stuck->webView);
        g_timeout_add(2000, reload_views_timeout, NULL);
    } else {
        g_printerr("bb10-engine: view %u (%s) stalled at %.3f; automatic restart"
            " disabled (BB10_ENGINE_AUTO_RESTART=1 enables it)\n",
            stuck->id, stuck->lastURL ? stuck->lastURL : "",
            webkit_web_view_get_estimated_load_progress(stuck->webView));
        stuck->watchdogArmed = FALSE;
    }
    return G_SOURCE_CONTINUE;
}

static gboolean on_load_failed(WebKitWebView* webView, WebKitLoadEvent event, const char* uri,
    GError* error, gpointer userData)
{
    UNUSED_PARAM(webView);
    UNUSED_PARAM(event);

    ServiceView* view = (ServiceView*)userData;
    GString* value = g_string_new(NULL);
    g_string_append(value, "{\"uri\":");
    json_append_escaped(value, uri ? uri : "");
    g_string_append(value, ",\"message\":");
    json_append_escaped(value, error ? error->message : "unknown");
    g_string_append_c(value, '}');
    emit_web_event(view, "DocumentLoadFailed", value->str);
    navigation_done(view);
    g_string_free(value, TRUE);
    return FALSE;
}

static void on_notify_title(GObject* object, GParamSpec*, gpointer userData)
{
    ServiceView* view = (ServiceView*)userData;
    const char* title = webkit_web_view_get_title(WEBKIT_WEB_VIEW(object));
    GString* value = g_string_new(NULL);
    json_append_escaped(value, title ? title : "");
    emit_property_event(view, "Title", value->str);
    g_string_free(value, TRUE);
}

static void emit_location_change(ServiceView* view)
{
    const char* uri = webkit_web_view_get_uri(view->webView);
    GString* value = g_string_new("{\"url\":");
    json_append_escaped(value, uri ? uri : "");
    g_string_append(value, ",\"navigationType\":\"Other\"}");
    emit_web_event(view, "LocationChange", value->str);
    g_string_free(value, TRUE);

    GString* property = g_string_new(NULL);
    json_append_escaped(property, uri ? uri : "");
    emit_property_event(view, "Location", property->str);
    g_string_free(property, TRUE);
}

static void on_notify_uri(GObject* object, GParamSpec*, gpointer userData)
{
    UNUSED_PARAM(object);
    ServiceView* view = (ServiceView*)userData;
    emit_location_change(view);
    emit_security_info(view);
}

static void on_notify_progress(GObject* object, GParamSpec*, gpointer userData)
{
    ServiceView* view = (ServiceView*)userData;
    double percent = webkit_web_view_get_estimated_load_progress(WEBKIT_WEB_VIEW(object)) * 100.0;
    char value[32];
    snprintf(value, sizeof value, "%.1f", percent);
    emit_property_event(view, "LoadProgress", value);
}

static void on_notify_can_go_back(GObject* object, GParamSpec*, gpointer userData)
{
    ServiceView* view = (ServiceView*)userData;
    emit_property_event(view, "CanGoBack",
        webkit_web_view_can_go_back(WEBKIT_WEB_VIEW(object)) ? "true" : "false");
}

static void on_notify_can_go_forward(GObject* object, GParamSpec*, gpointer userData)
{
    ServiceView* view = (ServiceView*)userData;
    emit_property_event(view, "CanGoForward",
        webkit_web_view_can_go_forward(WEBKIT_WEB_VIEW(object)) ? "true" : "false");
}

static void send_vkb_command(int mode, guint viewID)
{
    /* The virtual keyboard belongs to the app process that owns the Screen
     * context, not to this engine process.  The app listens on 127.0.0.1:8767
     * and calls virtualkeyboard_show/hide() itself.  mode: 0 hide, 1 show,
     * 2 show the symbol picker (BB10 SYM key). */
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    struct sockaddr_in address;
    memset(&address, 0, sizeof address);
    address.sin_family = AF_INET;
    address.sin_port = htons(8767);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    char command[32];
    int length = snprintf(command, sizeof command, "V %d %u", mode, viewID);
    if (length > 0)
        sendto(fd, command, (size_t)length, 0, (struct sockaddr*)&address, sizeof address);
    close(fd);
}

static const char* keyboard_focus_script =
    "(function(){"
    "function editable(el){if(!el)return false;var t=el.tagName;"
    "return t==='INPUT'||t==='TEXTAREA'||el.isContentEditable;}"
    "function send(v){try{window.webkit.messageHandlers.browser2026kb.postMessage(v?'1':'0');}catch(e){}}"
    "document.addEventListener('focusin',function(e){send(editable(e.target));},true);"
    "document.addEventListener('focusout',function(){"
    "setTimeout(function(){send(editable(document.activeElement));},0);},true);"
    "/* Keep the page scrollable when an overlay/modal locks html overflow with "
    "* inline overflow:hidden: direct touch scrolling targets the document. */"
    "function unlockScroll(){if(document.getElementById('__bb10_scroll_unlock'))return;"
    "var s=document.createElement('style');s.id='__bb10_scroll_unlock';"
    "s.textContent='html{overflow-y:auto!important}';"
    "(document.head||document.documentElement).appendChild(s);}"
    "if(document.documentElement)unlockScroll();else document.addEventListener('DOMContentLoaded',unlockScroll,true);"
    "/* While a modal locks html overflow, redirect wheel/touch-scroll events "
    "* from fixed overlays to the document so the page stays scrollable.  The "
    "* non-passive wheel listener is only attached while html overflow is "
    "* locked: an always-on listener marks the whole page as a synchronous "
    "* wheel region and forces every scroll event through the main thread. */"
    "function wheelHandler(e){"
    "var de=document.documentElement;"
    "if(!de||de.style.overflow!=='hidden'||e.defaultPrevented||e.ctrlKey)return;"
    "e.preventDefault();e.stopImmediatePropagation();"
    "var s=window.devicePixelRatio||1;"
    "window.scrollBy((e.deltaX||0)/s,(e.deltaY||0)/s);}"
    "var wheelAttached=false;"
    "function syncWheel(){var de=document.documentElement;"
    "var locked=!!de&&de.style.overflow==='hidden';"
    "if(locked&&!wheelAttached){window.addEventListener('wheel',wheelHandler,{capture:true,passive:false});wheelAttached=true;}"
    "else if(!locked&&wheelAttached){window.removeEventListener('wheel',wheelHandler,{capture:true,passive:false});wheelAttached=false;}}"
    "function observeWheel(){var de=document.documentElement;if(!de)return;syncWheel();"
    "try{new MutationObserver(syncWheel).observe(de,{attributes:true,attributeFilter:['style']});}catch(e){}}"
    "if(document.documentElement)observeWheel();else document.addEventListener('DOMContentLoaded',observeWheel,true);"
    "})();";

static void on_keyboard_message(WebKitUserContentManager*, JSCValue* value,
    gpointer userData)
{
    ServiceView* view = (ServiceView*)userData;
    gchar* text = value ? jsc_value_to_string(value) : NULL;
    gboolean show = text && strstr(text, "1");
    g_free(text);
    if (view->inputFocused == show)
        return;
    view->inputFocused = show;
    g_printerr("bb10-engine: view %u keyboard %s\n", view->id, show ? "show" : "hide");
    send_vkb_command(show ? 1 : 0, view->id);
    emit_web_event(view, "KeyboardRequestedEvent",
        show ? "{\"show\":true}" : "{\"show\":false}");
}

static ServiceView* view_for_web_view(WebKitWebView* webView)
{
    GHashTableIter iter;
    gpointer key, value;
    g_hash_table_iter_init(&iter, service->views);
    while (g_hash_table_iter_next(&iter, &key, &value)) {
        ServiceView* view = (ServiceView*)value;
        if (view->webView == webView)
            return view;
    }
    return NULL;
}

static void free_download(gpointer data)
{
    Download* item = (Download*)data;
    g_free(item->filename);
    g_free(item->tempPath);
    g_free(item->finalPath);
    g_free(item);
}

static void download_finished(WebKitDownload* download, gpointer userData)
{
    Download* item = (Download*)userData;
    ServiceView* view = (ServiceView*)g_hash_table_lookup(service->views,
        GUINT_TO_POINTER(item->viewID));
    if (item->done)
        return;
    item->done = TRUE;
    if (item->finalPath && item->tempPath && strcmp(item->finalPath, item->tempPath) != 0) {
        gchar* directory = g_path_get_dirname(item->finalPath);
        g_mkdir_with_parents(directory, 0755);
        g_free(directory);
        if (g_rename(item->tempPath, item->finalPath) != 0)
            g_printerr("bb10-engine: download %u move failed: %s\n",
                item->id, g_strerror(errno));
    }
    g_printerr("bb10-engine: download %u finished\n", item->id);
    if (view) {
        char json[256];
        snprintf(json, sizeof json,
            "{\"downloadId\":%u,\"downloadResult\":\"ResultSuccess\"}", item->id);
        emit_web_event(view, "DownloadFinished", json);
    }
}

static void download_failed(WebKitDownload* download, GError* error, gpointer userData)
{
    UNUSED_PARAM(download);
    UNUSED_PARAM(error);
    Download* item = (Download*)userData;
    ServiceView* view = (ServiceView*)g_hash_table_lookup(service->views,
        GUINT_TO_POINTER(item->viewID));
    if (item->done)
        return;
    item->done = TRUE;
    g_printerr("bb10-engine: download %u failed: %s\n", item->id,
        error ? error->message : "unknown");
    if (view) {
        char json[256];
        snprintf(json, sizeof json,
            "{\"downloadId\":%u,\"downloadResult\":\"ResultError\"}", item->id);
        emit_web_event(view, "DownloadFinished", json);
    }
}

static void download_received_data(WebKitDownload* download, guint64 dataLength, gpointer userData)
{
    UNUSED_PARAM(dataLength);
    Download* item = (Download*)userData;
    ServiceView* view = (ServiceView*)g_hash_table_lookup(service->views,
        GUINT_TO_POINTER(item->viewID));
    if (!view)
        return;
    /* WebKit emits received-data for every chunk; keep at most one progress
     * event per second so a download cannot flood the WebSocket and chrome. */
    static gint64 lastProgress;
    gint64 now = g_get_monotonic_time();
    if (now - lastProgress < G_USEC_PER_SEC)
        return;
    lastProgress = now;

    guint64 received = webkit_download_get_received_data_length(download);
    char json[256];
    snprintf(json, sizeof json,
        "{\"downloadId\":%u,\"downloadedSize\":%" G_GUINT64_FORMAT
        ",\"totalSize\":%" G_GUINT64_FORMAT "}",
        item->id, received, item->totalSize);
    emit_web_event(view, "DownloadProgress", json);
}

static void on_download_started(WebKitWebContext* context, WebKitDownload* download,
    gpointer userData)
{
    UNUSED_PARAM(context);
    UNUSED_PARAM(userData);

    WebKitWebView* webView = webkit_download_get_web_view(download);
    ServiceView* view = webView ? view_for_web_view(webView) : NULL;
    if (!view) {
        GHashTableIter iter;
        gpointer key, value;
        g_hash_table_iter_init(&iter, service->views);
        if (g_hash_table_iter_next(&iter, &key, &value))
            view = (ServiceView*)value;
    }
    if (!view) {
        webkit_download_cancel(download);
        return;
    }

    WebKitURIRequest* request = webkit_download_get_request(download);
    WebKitURIResponse* response = webkit_download_get_response(download);
    const char* uri = request ? webkit_uri_request_get_uri(request) : "";
    const char* suggested = response ? webkit_uri_response_get_suggested_filename(response) : NULL;
    const char* mime = response ? webkit_uri_response_get_mime_type(response) : "";
    guint64 total = response ? webkit_uri_response_get_content_length(response) : 0;
    gchar* derived = NULL;
    if (!suggested || !*suggested) {
        if (uri) {
            GUri* parsed = g_uri_parse(uri, G_URI_FLAGS_NONE, NULL);
            if (parsed) {
                const char* path = g_uri_get_path(parsed);
                if (path && *path) {
                    const char* slash = strrchr(path, '/');
                    if (slash && slash[1])
                        derived = g_strdup(slash + 1);
                }
                g_uri_unref(parsed);
            }
        }
        suggested = derived && *derived ? derived : "download.bin";
    }

    Download* item = g_new0(Download, 1);
    item->id = ++nextDownloadID;
    item->download = download;
    item->viewID = view->id;
    item->filename = g_strdup(suggested);
    item->totalSize = total;
    g_hash_table_insert(downloads, GUINT_TO_POINTER(item->id), item);

    gchar* directory = g_build_filename(g_get_home_dir(), "Downloads", NULL);
    g_mkdir_with_parents(directory, 0755);
    gchar* destination = g_build_filename(directory, suggested, NULL);
    g_free(directory);
    webkit_download_set_allow_overwrite(download, TRUE);
    webkit_download_set_destination(download, destination);
    item->tempPath = g_strdup(destination);

    GString* json = g_string_new(NULL);
    g_string_append_printf(json, "{\"downloadId\":%u,\"url\":", item->id);
    json_append_escaped(json, uri ? uri : "");
    g_string_append(json, ",\"filename\":");
    json_append_escaped(json, suggested);
    g_string_append(json, ",\"mimeType\":");
    json_append_escaped(json, mime ? mime : "application/octet-stream");
    g_string_append(json, ",\"tempFilename\":");
    json_append_escaped(json, destination);
    g_string_append_c(json, '}');
    g_printerr("bb10-engine: view %u download %u %s -> %s\n",
        view->id, item->id, uri ? uri : "", destination);
    emit_web_event(view, "DownloadRequest", json->str);
    g_string_free(json, TRUE);
    g_free(destination);
    g_free(derived);

    g_signal_connect(download, "received-data", G_CALLBACK(download_received_data), item);
    g_signal_connect(download, "finished", G_CALLBACK(download_finished), item);
    g_signal_connect(download, "failed", G_CALLBACK(download_failed), item);
}

static void close_pending_dialog(PendingDialog* pending, gboolean confirmed, const char* text)
{
    if (!pending || !pending->dialog)
        return;
    WebKitScriptDialogType type = webkit_script_dialog_get_dialog_type(pending->dialog);
    if (type == WEBKIT_SCRIPT_DIALOG_CONFIRM || type == WEBKIT_SCRIPT_DIALOG_BEFORE_UNLOAD_CONFIRM)
        webkit_script_dialog_confirm_set_confirmed(pending->dialog, confirmed);
    else if (type == WEBKIT_SCRIPT_DIALOG_PROMPT)
        webkit_script_dialog_prompt_set_text(pending->dialog, text ? text : "");
    webkit_script_dialog_close(pending->dialog);
    webkit_script_dialog_unref(pending->dialog);
    pending->dialog = NULL;
    if (pending->timeout)
        g_source_remove(pending->timeout);
    g_free(pending->text);
    g_free(pending);
}

static gboolean dialog_timeout(gpointer userData)
{
    PendingDialog* pending = (PendingDialog*)userData;
    pending->timeout = 0;
    if (pendingDialog == pending) {
        pendingDialog = NULL;
        ServiceView* view = (ServiceView*)g_hash_table_lookup(service->views,
            GUINT_TO_POINTER(pending->viewID));
        if (view)
            emit_web_event(view, "DialogRequested", "{\"dialogType\":\"DialogClosed\"}");
        close_pending_dialog(pending, FALSE, NULL);
    }
    return G_SOURCE_REMOVE;
}

static gboolean on_script_dialog(WebKitWebView* webView, WebKitScriptDialog* dialog,
    gpointer userData)
{
    UNUSED_PARAM(webView);
    ServiceView* view = (ServiceView*)userData;
    if (!view || !dialog)
        return FALSE;

    if (pendingDialog) {
        PendingDialog* old = pendingDialog;
        pendingDialog = NULL;
        close_pending_dialog(old, FALSE, NULL);
    }

    WebKitScriptDialogType type = webkit_script_dialog_get_dialog_type(dialog);
    const char* dialogType = "JavaScriptAlert";
    if (type == WEBKIT_SCRIPT_DIALOG_CONFIRM)
        dialogType = "JavaScriptConfirm";
    else if (type == WEBKIT_SCRIPT_DIALOG_PROMPT)
        dialogType = "JavaScriptPrompt";
    else if (type == WEBKIT_SCRIPT_DIALOG_BEFORE_UNLOAD_CONFIRM)
        dialogType = "BeforeUnloadConfirm";

    PendingDialog* pending = g_new0(PendingDialog, 1);
    pending->handle = ++nextDialogHandle;
    pending->viewID = view->id;
    pending->dialog = webkit_script_dialog_ref(dialog);
    pending->text = type == WEBKIT_SCRIPT_DIALOG_PROMPT
        ? g_strdup(webkit_script_dialog_prompt_get_default_text(dialog)) : NULL;
    pendingDialog = pending;

    GString* json = g_string_new(NULL);
    g_string_append_printf(json, "{\"dialogType\":\"%s\",\"waitHandle\":%u,\"message\":",
        dialogType, pending->handle);
    json_append_escaped(json, webkit_script_dialog_get_message(dialog));
    if (pending->text) {
        g_string_append(json, ",\"result\":");
        json_append_escaped(json, pending->text);
    }
    g_string_append_c(json, '}');
    g_printerr("bb10-engine: view %u dialog %s handle=%u\n",
        view->id, dialogType, pending->handle);
    emit_web_event(view, "DialogRequested", json->str);
    g_string_free(json, TRUE);

    pending->timeout = g_timeout_add_seconds(60, dialog_timeout, pending);
    return TRUE;
}

static void emit_security_info(ServiceView* view)
{
    const char* uri = webkit_web_view_get_uri(view->webView);
    GTlsCertificate* certificate = NULL;
    GTlsCertificateFlags errors = (GTlsCertificateFlags)0;
    gboolean secure = webkit_web_view_get_tls_info(view->webView, &certificate, &errors);
    const char* type = "SecureNone";
    if (secure)
        type = errors ? "SecureFailed" : "SecureFull";
    else if (uri && g_str_has_prefix(uri, "https://"))
        type = "SecureUnknown";

    char* domain = NULL;
    if (uri) {
        GUri* parsed = g_uri_parse(uri, G_URI_FLAGS_NONE, NULL);
        if (parsed) {
            domain = g_strdup(g_uri_get_host(parsed));
            g_uri_unref(parsed);
        }
    }
    if (!domain)
        domain = g_strdup("");

    GString* json = g_string_new(NULL);
    g_string_append_printf(json, "{\"type\":\"%s\",\"connectionInfo\":{\"domain\":", type);
    json_append_escaped(json, domain);
    g_string_append(json, ",\"certificateAuthority\":\"\",\"siteOwnership\":\"\","
        "\"certificateInfo\":{\"certificates\":[]}}}");
    emit_property_event(view, "SecurityInfo", json->str);
    g_string_free(json, TRUE);
    g_free(domain);
}

static long available_memory_kb(void)
{
    FILE* file = fopen("/proc/meminfo", "r");
    if (!file)
        return -1;
    char line[256];
    long value = -1;
    while (fgets(line, sizeof line, file)) {
        if (sscanf(line, "MemFree: %ld kB", &value) == 1)
            break;
    }
    fclose(file);
    return value;
}

static void append_menu_item(GString* json, gboolean* first, const char* name)
{
    if (!*first)
        g_string_append_c(json, ',');
    *first = FALSE;
    json_append_escaped(json, name);
}

static gboolean on_context_menu(WebKitWebView* webView, WebKitContextMenu* menu,
    WebKitHitTestResult* hit, gpointer userData)
{
    UNUSED_PARAM(webView);
    UNUSED_PARAM(menu);
    ServiceView* view = (ServiceView*)userData;
    if (!view || !hit)
        return FALSE;

    const char* link = webkit_hit_test_result_get_link_uri(hit);
    const char* image = webkit_hit_test_result_get_image_uri(hit);
    guint flags = webkit_hit_test_result_get_context(hit);
    g_free(view->contextLinkURI);
    g_free(view->contextImageURI);
    g_free(view->findText);
    view->contextLinkURI = link && *link ? g_strdup(link) : NULL;
    view->contextImageURI = image && *image ? g_strdup(image) : NULL;

    gboolean isLink = view->contextLinkURI != NULL;
    gboolean isImage = view->contextImageURI != NULL;
    gboolean editable = (flags & WEBKIT_HIT_TEST_RESULT_CONTEXT_EDITABLE) != 0;
    gboolean selection = (flags & WEBKIT_HIT_TEST_RESULT_CONTEXT_SELECTION) != 0;

    GString* json = g_string_new("{\"contextMenuSource\":\"Touch\",\"defaultMenu\":\"ContextMenu\",");
    g_string_append(json, "\"isImage\":");
    g_string_append(json, isImage ? "true" : "false");
    if (isLink) {
        g_string_append(json, ",\"url\":");
        json_append_escaped(json, view->contextLinkURI);
    }
    if (isImage) {
        g_string_append(json, ",\"src\":");
        json_append_escaped(json, view->contextImageURI);
    }
    g_string_append(json, ",\"menuItems\":[");
    gboolean first = TRUE;
    if (isLink) {
        append_menu_item(json, &first, "OpenLink");
        append_menu_item(json, &first, "OpenLinkInNewTab");
        append_menu_item(json, &first, "CopyLink");
        append_menu_item(json, &first, "SaveLinkAs");
        append_menu_item(json, &first, "AddLinkToBookmarks");
    }
    if (isImage) {
        append_menu_item(json, &first, "SaveImage");
        append_menu_item(json, &first, "CopyImageLink");
        append_menu_item(json, &first, "ViewImage");
    }
    if (editable) {
        append_menu_item(json, &first, "Cut");
        append_menu_item(json, &first, "Copy");
        append_menu_item(json, &first, "Paste");
        append_menu_item(json, &first, "SelectAll");
    } else if (selection) {
        append_menu_item(json, &first, "Copy");
        append_menu_item(json, &first, "SelectAll");
    } else {
        append_menu_item(json, &first, "SelectAll");
    }
    append_menu_item(json, &first, "Cancel");
    g_string_append(json, "]}");
    g_printerr("bb10-engine: view %u context menu link=%s image=%s editable=%d\n",
        view->id, isLink ? view->contextLinkURI : "-",
        isImage ? view->contextImageURI : "-", editable ? 1 : 0);
    emit_web_event(view, "ContextMenuRequestEvent", json->str);
    g_string_free(json, TRUE);
    return TRUE;
}

static void on_context_menu_dismissed(WebKitWebView* webView, gpointer userData)
{
    UNUSED_PARAM(webView);
    ServiceView* view = (ServiceView*)userData;
    emit_web_event(view, "ContextMenuCancelEvent", "{\"type\":\"ContextMenu\"}");
}

static void emit_find_result(ServiceView* view, gboolean matched, guint matches, guint index)
{
    char json[160];
    snprintf(json, sizeof json,
        "{\"isMatched\":%s,\"numMatches\":%u,\"currentIndex\":%u}",
        matched ? "true" : "false", matches, index);
    emit_web_event(view, "FindString", json);
}

static void on_find_found(WebKitFindController* controller, guint matchCount, gpointer userData)
{
    UNUSED_PARAM(controller);
    ServiceView* view = (ServiceView*)userData;
    view->findMatches = matchCount;
    if (view->findIndex == 0 || view->findIndex > matchCount)
        view->findIndex = 1;
    g_printerr("bb10-engine: view %u find %u matches index %u\n",
        view->id, matchCount, view->findIndex);
    emit_find_result(view, TRUE, matchCount, view->findIndex);
}

static void on_find_not_found(WebKitFindController* controller, gpointer userData)
{
    UNUSED_PARAM(controller);
    ServiceView* view = (ServiceView*)userData;
    view->findMatches = 0;
    view->findIndex = 0;
    emit_find_result(view, FALSE, 0, 0);
}

static ServiceView* create_view_with_id(const char* groupName, const char* windowId);

static ServiceView* create_view(const char* groupName)
{
    return create_view_with_id(groupName, NULL);
}

static ServiceView* create_view_with_id(const char* groupName, const char* windowId)
{
    ServiceView* view = g_new0(ServiceView, 1);
    view->id = ++service->nextViewID;
    view->width = 720;
    view->height = 720; /* full Classic panel height, no bottom bar */
    view->visible = TRUE;
    view->propertyEventsAll = TRUE;
    view->webEventsAll = TRUE;
    view->propertyEvents = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    view->webEvents = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    view->groupName = g_strdup(groupName ? groupName : "");
    /* Direct rendering (the WebProcess owns a Screen window in this group)
     * is experimental; it is enabled explicitly with BB10_USE_DIRECT=1. */
    if (view->groupName && *view->groupName && !g_getenv("BB10_NO_DIRECT"))
        g_setenv("BB10_DIRECT_GROUP", view->groupName, TRUE);

    /* Create the display with the shell's group before the WebView/toplevel
     * is constructed.  Reparenting a toplevel that was created before the
     * group was known leaves it as an application window: the Screen window
     * joins the group nominally, but WebKit never paints into it.  The
     * standalone test (display created with the group) paints normally. */
    if (view->groupName && *view->groupName) {
        GError* error = nullptr;
        view->display = wpe_display_bb10_new(view->groupName, windowId, &error);
        if (!view->display)
            g_clear_error(&error);
    }

    WPEDisplay* display = view->display ? view->display : service->display;
    view->webView = WEBKIT_WEB_VIEW(g_object_new(WEBKIT_TYPE_WEB_VIEW,
        "display", display, "settings", service->settings, NULL));
    view->wpeView = webkit_web_view_get_wpe_view(view->webView);
    /* Viewport parity with stock content WebView on the Classic: full panel
     * viewport displays a 390 CSS px wide viewport (page zoom 1.84375). */
    webkit_web_view_set_zoom_level(view->webView, 1.84375);
    /* WPE WebPageProxy defaults to a transparent background.  The direct-quad
     * presenter has no opaque page surface underneath, so transparent regions
     * rendered black; use the stock browser's opaque white page background.
     * This also gives Skia damage clearing an opaque background color. */
    WebKitColor defaultBackground = { 1.0, 1.0, 1.0, 1.0 };
    webkit_web_view_set_background_color(view->webView, &defaultBackground);

    /* Focus reporting for the virtual keyboard.  WebKit does not expose a
     * public "editable focused" signal, so report DOM focus changes from an
     * injected script. */
    WebKitUserContentManager* contentManager = webkit_web_view_get_user_content_manager(view->webView);
    if (contentManager) {
        g_signal_connect(contentManager, "script-message-received::browser2026kb",
            G_CALLBACK(on_keyboard_message), view);
        webkit_user_content_manager_register_script_message_handler(contentManager,
            "browser2026kb", NULL);
        WebKitUserScript* script = webkit_user_script_new(keyboard_focus_script,
            WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES, WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START,
            NULL, NULL);
        webkit_user_content_manager_add_script(contentManager, script);
        webkit_user_script_unref(script);
    }

    g_signal_connect(view->webView, "load-changed", G_CALLBACK(on_load_changed), view);
    g_signal_connect(view->webView, "load-failed", G_CALLBACK(on_load_failed), view);
    g_signal_connect(view->webView, "notify::title", G_CALLBACK(on_notify_title), view);
    g_signal_connect(view->webView, "notify::uri", G_CALLBACK(on_notify_uri), view);
    g_signal_connect(view->webView, "notify::estimated-load-progress", G_CALLBACK(on_notify_progress), view);
    g_signal_connect(view->webView, "notify::can-go-back", G_CALLBACK(on_notify_can_go_back), view);
    g_signal_connect(view->webView, "notify::can-go-forward", G_CALLBACK(on_notify_can_go_forward), view);
    g_signal_connect(view->webView, "context-menu", G_CALLBACK(on_context_menu), view);
    g_signal_connect(view->webView, "script-dialog", G_CALLBACK(on_script_dialog), view);
    g_signal_connect(view->webView, "create", G_CALLBACK(on_create), view);
    g_signal_connect(view->webView, "close", G_CALLBACK(on_close_window), view);
    WebKitFindController* find = webkit_web_view_get_find_controller(view->webView);
    if (find) {
        g_signal_connect(find, "found-text", G_CALLBACK(on_find_found), view);
        g_signal_connect(find, "failed-to-find-text", G_CALLBACK(on_find_not_found), view);
    }
    g_signal_connect(view->webView, "context-menu-dismissed", G_CALLBACK(on_context_menu_dismissed), view);

    if (view->wpeView) {
        if (WPEToplevel* toplevel = wpe_view_get_toplevel(view->wpeView)) {
            if (view->groupName && *view->groupName && WPE_IS_TOPLEVEL_BB10(toplevel))
                wpe_toplevel_bb10_set_group_name(toplevel, view->groupName);
            wpe_toplevel_resize(toplevel, view->width, view->height);
            wpe_toplevel_bb10_set_position(toplevel, view->x, view->y);
            wpe_toplevel_bb10_set_visible(toplevel, view->visible && !app_suspended());
        }
        wpe_view_set_visible(view->wpeView, !app_suspended());
    }

    g_hash_table_insert(service->views, GUINT_TO_POINTER(view->id), view);
    start_view_input(view);

    GString* created = g_string_new(NULL);
    g_string_append_printf(created, "{\"id\":%u,\"width\":%d,\"height\":%d}",
        view->id, view->width, view->height);
    emit_event(view->id, "Created", created->str);
    g_string_free(created, TRUE);
    return view;
}

static void append_view_state(GString* out, ServiceView* view)
{
    const char* uri = webkit_web_view_get_uri(view->webView);
    const char* title = webkit_web_view_get_title(view->webView);
    g_string_append_printf(out, "{\"id\":%u,\"url\":", view->id);
    json_append_escaped(out, uri ? uri : "");
    g_string_append(out, ",\"title\":");
    json_append_escaped(out, title ? title : "");
    g_string_append_printf(out, ",\"loading\":%s,\"progress\":%.4f,\"canGoBack\":%s,\"canGoForward\":%s",
        (webkit_web_view_is_loading(view->webView) && !view->stalled) ? "true" : "false",
        view->stalled ? 1.0 : webkit_web_view_get_estimated_load_progress(view->webView),
        webkit_web_view_can_go_back(view->webView) ? "true" : "false",
        webkit_web_view_can_go_forward(view->webView) ? "true" : "false");
    g_string_append_printf(out, ",\"x\":%d,\"y\":%d,\"width\":%d,\"height\":%d,\"visible\":%s,\"focused\":%s}",
        view->x, view->y, view->width, view->height,
        view->visible ? "true" : "false", view->focused ? "true" : "false");
}

static void respond(SoupServerMessage* msg, guint status, const char* contentType, const char* body)
{
    soup_server_message_set_status(msg, status, NULL);
    soup_server_message_set_response(msg, contentType, SOUP_MEMORY_COPY, body, strlen(body));

    /* The chrome page is local://; synchronous XHR to the loopback service is
     * cross-origin, so allow it explicitly. */
    SoupMessageHeaders* headers = soup_server_message_get_response_headers(msg);
    soup_message_headers_replace(headers, "Access-Control-Allow-Origin", "*");
    soup_message_headers_replace(headers, "Access-Control-Allow-Methods", "GET, POST, OPTIONS");
    soup_message_headers_replace(headers, "Access-Control-Allow-Headers", "Content-Type");
}

static void respond_text(SoupServerMessage* msg, const char* body)
{
    respond(msg, SOUP_STATUS_OK, "text/plain; charset=utf-8", body);
}

static void respond_json(SoupServerMessage* message, GString* json)
{
    respond(message, SOUP_STATUS_OK, "application/json; charset=utf-8", json->str);
}

static GHashTable* request_params(SoupServerMessage* msg, GHashTable* query)
{
    GHashTable* params = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    if (query) {
        GHashTableIter iter;
        gpointer key, value;
        g_hash_table_iter_init(&iter, query);
        while (g_hash_table_iter_next(&iter, &key, &value))
            g_hash_table_insert(params, g_strdup((const char*)key), g_strdup((const char*)value));
    }

    SoupMessageBody* body = soup_server_message_get_request_body(msg);
    if (body) {
        GBytes* bytes = soup_message_body_flatten(body);
        gsize size = 0;
        const char* data = static_cast<const char*>(g_bytes_get_data(bytes, &size));
        if (data && size) {
            GError* error = NULL;
            GHashTable* form = g_uri_parse_params(data, size, "&", G_URI_PARAMS_WWW_FORM, &error);
            if (form) {
                GHashTableIter iter;
                gpointer key, value;
                g_hash_table_iter_init(&iter, form);
                while (g_hash_table_iter_next(&iter, &key, &value))
                    g_hash_table_insert(params, g_strdup((const char*)key), g_strdup((const char*)value));
                g_hash_table_unref(form);
            } else {
                g_clear_error(&error);
            }
        }
        g_bytes_unref(bytes);
    }
    return params;
}

static const char* param(GHashTable* params, const char* name)
{
    return params ? (const char*)g_hash_table_lookup(params, name) : NULL;
}

static gboolean arg_bool(const char* value, gboolean fallback)
{
    if (!value)
        return fallback;
    return !(!strcmp(value, "0") || !strcmp(value, "false") || !strcmp(value, "False"));
}

/* Parses a JSON array of strings without requiring a JSON library. */
static void parse_name_list(const char* value, GHashTable* target)
{
    if (!value)
        return;
    g_hash_table_remove_all(target);
    if (value[0] != '[')
        return;

    const char* p = value;
    while ((p = strchr(p, '"'))) {
        ++p;
        const char* end = strchr(p, '"');
        if (!end)
            break;
        gchar* name = g_strndup(p, (gsize)(end - p));
        g_hash_table_add(target, name);
        p = end + 1;
    }
}

/* Snapshot helpers. */
typedef struct {
    GMainLoop* loop;
    WebKitImage* image;
    GError* error;
} SnapshotRequest;

static void snapshot_finished(GObject* source, GAsyncResult* result, gpointer userData)
{
    SnapshotRequest* request = (SnapshotRequest*)userData;
    request->image = webkit_web_view_get_snapshot_finish(WEBKIT_WEB_VIEW(source), result, &request->error);
    g_main_loop_quit(request->loop);
}

static gboolean write_png(const char* path, GBytes* bytes, int width, int height, int stride)
{
    gsize size = 0;
    const unsigned char* source = static_cast<const unsigned char*>(g_bytes_get_data(bytes, &size));
    if (!source || width <= 0 || height <= 0 || stride < width * 4)
        return FALSE;

    FILE* file = fopen(path, "wb");
    if (!file)
        return FALSE;

    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    png_infop info = png ? png_create_info_struct(png) : NULL;
    if (!png || !info || setjmp(png_jmpbuf(png))) {
        if (png)
            png_destroy_write_struct(&png, info ? &info : NULL);
        fclose(file);
        return FALSE;
    }

    png_init_io(png, file);
    png_set_IHDR(png, info, width, height, 8, PNG_COLOR_TYPE_RGB,
        PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
    png_write_info(png, info);

    unsigned char* row = static_cast<unsigned char*>(g_malloc((size_t)width * 3));
    for (int y = 0; y < height; ++y) {
        const unsigned char* src = source + (size_t)y * stride;
        for (int x = 0; x < width; ++x) {
            row[x * 3 + 0] = src[x * 4 + 2];
            row[x * 3 + 1] = src[x * 4 + 1];
            row[x * 3 + 2] = src[x * 4 + 0];
        }
        png_write_row(png, row);
    }
    g_free(row);
    png_write_end(png, NULL);
    png_destroy_write_struct(&png, &info);
    fclose(file);
    return TRUE;
}

typedef struct {
    ServiceView* view;
    guint resultID;
} JavaScriptRequest;

static void javascript_finished(GObject* source, GAsyncResult* result, gpointer userData)
{
    JavaScriptRequest* request = (JavaScriptRequest*)userData;
    GError* error = NULL;
    JSCValue* value = webkit_web_view_evaluate_javascript_finish(WEBKIT_WEB_VIEW(source), result, &error);
    char* json = value ? jsc_value_to_json(value, 0) : NULL;
    GString* message = g_string_new(NULL);
    g_string_append_printf(message, "{\"resultId\":%u,\"resultString\":", request->resultID);
    if (json) {
        g_string_append(message, json);
        g_free(json);
    } else {
        g_string_append(message, "null");
    }
    g_string_append_c(message, '}');
    g_clear_error(&error);
    if (value)
        g_object_unref(value);
    emit_web_event(request->view, "JavaScriptResult", message->str);
    g_string_free(message, TRUE);
    g_free(request);
}

static void call_handler(SoupServer* server, SoupServerMessage* msg, const char* path,
    GHashTable* query, gpointer)
{
    UNUSED_PARAM(server);
    UNUSED_PARAM(path);

    if (!strcmp(soup_server_message_get_method(msg), "OPTIONS")) {
        respond_text(msg, "OK");
        return;
    }

    GHashTable* params = request_params(msg, query);
    if (!token_is_valid(param(params, "token"))) {
        respond(msg, SOUP_STATUS_FORBIDDEN, "text/plain", "ERR forbidden");
        g_hash_table_unref(params);
        return;
    }

    const char* method = param(params, "method");
    if (!method) {
        respond(msg, SOUP_STATUS_BAD_REQUEST, "text/plain", "ERR missing method");
        g_hash_table_unref(params);
        return;
    }
    if (!strncmp(method, "webview.", 8))
        method += 8;

    const char* idString = param(params, "id");
    if (!idString)
        idString = param(params, "arg0");

    if (g_getenv("BB10_ENGINE_TRACE_CALLS"))
        g_printerr("bb10-engine: call %s id=%s\n", method, idString ? idString : "-");

    if (!strcmp(method, "reset") || !strcmp(method, "destroyAll")) {
        /* A relaunched shell starts before the engine does.  Views from the
         * previous app process stay alive (their Screen windows are gone but
         * the WPE views are not), and the shell's new view ids start at 1
         * again.  Clear them before the first create. */
        GList* ids = NULL;
        GHashTableIter iter;
        gpointer key, value;
        g_hash_table_iter_init(&iter, service->views);
        while (g_hash_table_iter_next(&iter, &key, &value))
            ids = g_list_prepend(ids, key);
        guint count = g_list_length(ids);
        for (GList* item = ids; item; item = item->next)
            view_destroy((ServiceView*)g_hash_table_lookup(service->views, item->data));
        g_list_free(ids);
        char result[32];
        snprintf(result, sizeof result, "%u", count);
        respond_text(msg, result);
    } else if (!strcmp(method, "create")) {
        long freeMemory = available_memory_kb();
        if (freeMemory >= 0 && freeMemory < 128 * 1024) {
            g_printerr("bb10-engine: refusing view: only %ld kB free\n", freeMemory);
            respond_text(msg, "ERR low memory");
            g_hash_table_unref(params);
            return;
        }
        guint maxViews = 3;
        if (const char* maxViewsString = g_getenv("BB10_ENGINE_MAX_VIEWS"))
            maxViews = (guint)g_ascii_strtoull(maxViewsString, NULL, 10);
        if (maxViews && g_hash_table_size(service->views) >= maxViews) {
            /* Keep the shared WebProcess bounded: more views means more
             * heap, more background stores and more eMMC paging. */
            g_printerr("bb10-engine: refusing view: %u views open (max %u)\n",
                g_hash_table_size(service->views), maxViews);
            respond_text(msg, "ERR max views");
            g_hash_table_unref(params);
            return;
        }
        const char* group = param(params, "group");
        if (!group)
            group = param(params, "arg1");
        ServiceView* view = create_view(group);
        char result[32];
        snprintf(result, sizeof result, "%u", view->id);
        respond_text(msg, result);
    } else if (!strcmp(method, "destroy") || !strcmp(method, "delete")
        || !strcmp(method, "destroyIfNotRejectedByUser")) {
        g_printerr("bb10-engine: %s id=%s\n", method, idString ? idString : "-");
        ServiceView* view = view_for_id(idString);
        if (!view) {
            respond_text(msg, "ERR no view");
        } else {
            view_destroy(view);
            respond_text(msg, "OK");
        }
    } else if (!strcmp(method, "load") || !strcmp(method, "loadUrl") || !strcmp(method, "loadURL")) {
        ServiceView* view = view_for_id(idString);
        const char* url = param(params, "arg1");
        if (!url)
            url = param(params, "url");
        long freeMemory = available_memory_kb();
        if (freeMemory >= 0 && freeMemory < 128 * 1024)
            respond_text(msg, "ERR low memory");
        else if (!view || !url)
            respond_text(msg, "ERR bad args");
        else {
            /* On BB10/WPE a load issued while the view is still loading can
             * wedge the shared WebProcess: the new navigation stays at 0.1
             * and every later load hangs too.  Cancel first. */
            queue_load(view, url);
            respond_text(msg, "OK");
        }
    } else if (!strcmp(method, "loadHtml") || !strcmp(method, "loadStringWithBase")) {
        ServiceView* view = view_for_id(idString);
        const char* html = param(params, "arg1");
        const char* base = param(params, "arg2");
        if (!view || !html)
            respond_text(msg, "ERR bad args");
        else {
            if (webkit_web_view_is_loading(view->webView))
                webkit_web_view_stop_loading(view->webView);
            webkit_web_view_load_html(view->webView, html, base);
            respond_text(msg, "OK");
        }
    } else if (!strcmp(method, "loadString")) {
        ServiceView* view = view_for_id(idString);
        const char* html = param(params, "arg1");
        if (!view || !html)
            respond_text(msg, "ERR bad args");
        else {
            if (webkit_web_view_is_loading(view->webView))
                webkit_web_view_stop_loading(view->webView);
            webkit_web_view_load_html(view->webView, html, NULL);
            respond_text(msg, "OK");
        }
    } else if (!strcmp(method, "reload")) {
        ServiceView* view = view_for_id(idString);
        if (view) {
            const char* uri = webkit_web_view_get_uri(view->webView);
            if (uri && *uri)
                queue_load(view, uri);
        }
        respond_text(msg, view ? "OK" : "ERR no view");
    } else if (!strcmp(method, "stop")) {
        ServiceView* view = view_for_id(idString);
        if (view)
            webkit_web_view_stop_loading(view->webView);
        respond_text(msg, view ? "OK" : "ERR no view");
    } else if (!strcmp(method, "goBack")) {
        ServiceView* view = view_for_id(idString);
        if (view)
            webkit_web_view_go_back(view->webView);
        respond_text(msg, view ? "OK" : "ERR no view");
    } else if (!strcmp(method, "back")) {
        ServiceView* target = view_for_back();
        if (target)
            webkit_web_view_go_back(target->webView);
        respond_text(msg, target ? "OK" : "ERR no back");
    } else if (!strcmp(method, "goForward")) {
        ServiceView* view = view_for_id(idString);
        if (view)
            webkit_web_view_go_forward(view->webView);
        respond_text(msg, view ? "OK" : "ERR no view");
    } else if (!strcmp(method, "setGeometry")) {
        ServiceView* view = view_for_id(idString);
        if (!view) {
            respond_text(msg, "ERR no view");
        } else {
            const char* x = param(params, "arg1");
            const char* y = param(params, "arg2");
            const char* w = param(params, "arg3");
            const char* h = param(params, "arg4");
            if (x) view->x = atoi(x);
            if (y) view->y = atoi(y);
            if (w) view->width = atoi(w);
            if (h) view->height = atoi(h);
            if (view->wpeView && view->width > 0 && view->height > 0) {
                if (WPEToplevel* toplevel = wpe_view_get_toplevel(view->wpeView)) {
                    /* Apply the shell's real viewport origin.  The stock shell
                     * moves page windows with the chrome during tabbar/peek
                     * animations and expects each child window to follow its
                     * own viewport.  The old clamp to x=0 left the page in
                     * place while the chrome moved, so the page covered the
                     * tab UI.  The animation callback still reports the
                     * requested x through PropertyViewportEvent, so the shell
                     * does not loop. */
                    wpe_toplevel_bb10_set_position(toplevel, view->x, view->y);
                    wpe_toplevel_resize(toplevel, view->width, view->height);
                    wpe_toplevel_bb10_set_visible(toplevel, view->visible && !app_suspended());
                }
            }
            GString* value = g_string_new(NULL);
            g_string_append_printf(value, "{\"x\":%d,\"y\":%d,\"width\":%d,\"height\":%d}",
                view->x, view->y, view->width, view->height);
            emit_property_event(view, "Viewport", value->str);
            g_string_free(value, TRUE);
            persist_direct_geometry(view);
            respond_text(msg, "OK");
        }
    } else if (!strcmp(method, "setVisible")) {
        ServiceView* view = view_for_id(idString);
        if (view) {
            view->visible = arg_bool(param(params, "arg1"), TRUE);
            if (view->wpeView) {
                if (WPEToplevel* toplevel = wpe_view_get_toplevel(view->wpeView))
                    wpe_toplevel_bb10_set_visible(toplevel, view->visible && !app_suspended());
                /* Keep the WPE view mapped.  On this backend, unmapping a view
                 * (wpe_view_set_visible(FALSE)) stops the WebProcess from
                 * producing frames, and mapping it again does not restart
                 * them: a tab hidden while on about:newtab then shown for a
                 * page stays blank forever.  Hide the Screen window instead. */
                wpe_view_set_visible(view->wpeView, !app_suspended());
                if (view->visible && !app_suspended()) {
                    /* A page loaded while its window was hidden may have no
                     * painted frame in the Screen buffer (white tab on
                     * switch).  A one-pixel resize forces WebKit to lay out
                     * and paint the current content.  Do it on idle: the
                     * stock chrome calls setVisible synchronously and must
                     * not wait for layout. */
                    g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, repaint_view_idle,
                        GUINT_TO_POINTER(view->id), NULL);
                }
            }
            emit_property_event(view, "Visible", view->visible ? "true" : "false");
            persist_direct_geometry(view);
        }
        respond_text(msg, view ? "OK" : "ERR no view");
    } else if (!strcmp(method, "pointer")) {
        ServiceView* view = view_for_id(idString);
        if (!view) {
            respond_text(msg, "ERR no view");
        } else {
            int buttons = atoi(param(params, "arg1") ? param(params, "arg1") : "0");
            double x = g_ascii_strtod(param(params, "arg2") ? param(params, "arg2") : "0", NULL);
            double y = g_ascii_strtod(param(params, "arg3") ? param(params, "arg3") : "0", NULL);
            int modifiers = atoi(param(params, "arg4") ? param(params, "arg4") : "0");
            dispatch_pointer(view, x, y, buttons, modifiers);
            respond_text(msg, "OK");
        }
    } else if (!strcmp(method, "mouse")) {
        ServiceView* view = view_for_id(idString);
        if (!view || !view->wpeView) {
            respond_text(msg, "ERR no view");
        } else {
            int button = atoi(param(params, "arg1") ? param(params, "arg1") : "1");
            int down = atoi(param(params, "arg2") ? param(params, "arg2") : "1");
            double x = g_ascii_strtod(param(params, "arg3") ? param(params, "arg3") : "0", NULL);
            double y = g_ascii_strtod(param(params, "arg4") ? param(params, "arg4") : "0", NULL);
            WPEEvent* event = wpe_event_pointer_button_new(
                down ? WPE_EVENT_POINTER_DOWN : WPE_EVENT_POINTER_UP,
                view->wpeView, WPE_INPUT_SOURCE_MOUSE,
                (guint32)(g_get_monotonic_time() / 1000), (WPEModifiers)0,
                (guint)button, x, y, 1);
            if (event) {
                wpe_view_focus_in(view->wpeView);
                wpe_view_event(view->wpeView, event);
                wpe_event_unref(event);
            }
            respond_text(msg, "OK");
        }
    } else if (!strcmp(method, "touch")) {
        ServiceView* view = view_for_id(idString);
        if (!view || !view->wpeView) {
            respond_text(msg, "ERR no view");
        } else {
            int kind = atoi(param(params, "arg1") ? param(params, "arg1") : "0");
            guint32 sequence = (guint32)g_ascii_strtoull(
                param(params, "arg2") ? param(params, "arg2") : "1", NULL, 10);
            double x = g_ascii_strtod(param(params, "arg3") ? param(params, "arg3") : "0", NULL);
            double y = g_ascii_strtod(param(params, "arg4") ? param(params, "arg4") : "0", NULL);
            dispatch_touch(view, kind, sequence, x, y);
            respond_text(msg, "OK");
        }
    } else if (!strcmp(method, "keyEvent")) {
        ServiceView* view = view_for_id(idString);
        if (!view) {
            respond_text(msg, "ERR no view");
        } else {
            gboolean down = arg_bool(param(params, "arg1"), TRUE);
            guint keycode = (guint)g_ascii_strtoull(
                param(params, "arg2") ? param(params, "arg2") : "0", NULL, 10);
            guint keyval = (guint)g_ascii_strtoull(
                param(params, "arg3") ? param(params, "arg3") : "0", NULL, 10);
            guint modifiers = (guint)g_ascii_strtoull(
                param(params, "arg4") ? param(params, "arg4") : "0", NULL, 10);
            dispatch_key(view->id, down, keycode, keyval, modifiers);
            respond_text(msg, "OK");
        }
    } else if (!strncmp(method, "download.", 9)) {
        const char* action = method + 9;
        unsigned downloadID = idString ? (unsigned)g_ascii_strtoull(idString, NULL, 10) : 0;
        Download* item = (Download*)g_hash_table_lookup(downloads, GUINT_TO_POINTER(downloadID));
        if (!item) {
            respond_text(msg, "ERR no download");
        } else if (!strcmp(action, "updateDownload")) {
            const char* choice = param(params, "arg1");
            const char* name = param(params, "arg2");
            if (choice && !strcmp(choice, "ActionDiscard")) {
                webkit_download_cancel(item->download);
                if (item->tempPath)
                    g_remove(item->tempPath);
                item->done = TRUE;
            } else if (choice && !strcmp(choice, "ActionSave") && name && *name) {
                gchar* destination = NULL;
                if (name[0] == '/') {
                    destination = g_strdup(name);
                } else {
                    gchar* directory = g_build_filename(g_get_home_dir(), "Downloads", NULL);
                    g_mkdir_with_parents(directory, 0755);
                    destination = g_build_filename(directory, name, NULL);
                    g_free(directory);
                }
                g_free(item->finalPath);
                item->finalPath = destination;
                webkit_download_set_destination(item->download, destination);
            }
            respond_text(msg, "OK");
        } else if (!strcmp(action, "cancelDownload") || !strcmp(action, "removeDownload")) {
            webkit_download_cancel(item->download);
            item->done = TRUE;
            respond_text(msg, "OK");
        } else {
            respond_text(msg, "OK");
        }
    } else if (!strcmp(method, "dialogResponse")) {
        ServiceView* view = view_for_id(idString);
        const char* handle = param(params, "arg1");
        const char* accepted = param(params, "arg2");
        const char* text = param(params, "arg3");
        if (view && pendingDialog && handle
            && (guint)g_ascii_strtoull(handle, NULL, 10) == pendingDialog->handle) {
            PendingDialog* pending = pendingDialog;
            pendingDialog = NULL;
            gboolean confirmed = arg_bool(accepted, FALSE);
            char* decoded = NULL;
            if (text && *text)
                decoded = g_uri_unescape_string(text, NULL);
            close_pending_dialog(pending, confirmed, decoded ? decoded : "");
            g_free(decoded);
        }
        respond_text(msg, view ? "OK" : "ERR no view");
    } else if (!strcmp(method, "handleContextMenuResponse")) {
        ServiceView* view = view_for_id(idString);
        const char* action = param(params, "arg1");
        if (!view || !action) {
            respond_text(msg, "ERR bad args");
        } else {
            if (!strcmp(action, "OpenLink") && view->contextLinkURI)
                queue_load(view, view->contextLinkURI);
            else if (!strcmp(action, "ViewImage") && view->contextImageURI)
                queue_load(view, view->contextImageURI);
            else if (!strcmp(action, "SaveLinkAs") && view->contextLinkURI)
                webkit_web_view_download_uri(view->webView, view->contextLinkURI);
            else if (!strcmp(action, "SaveImage") && view->contextImageURI)
                webkit_web_view_download_uri(view->webView, view->contextImageURI);
            else if (!strcmp(action, "Copy"))
                webkit_web_view_execute_editing_command(view->webView, "Copy");
            else if (!strcmp(action, "Cut"))
                webkit_web_view_execute_editing_command(view->webView, "Cut");
            else if (!strcmp(action, "Paste"))
                webkit_web_view_execute_editing_command(view->webView, "Paste");
            else if (!strcmp(action, "SelectAll"))
                webkit_web_view_execute_editing_command(view->webView, "SelectAll");
            else if (!strcmp(action, "Select"))
                webkit_web_view_execute_editing_command(view->webView, "SelectAll");
            respond_text(msg, "OK");
        }
    } else if (!strcmp(method, "downloadUrl")) {
        ServiceView* view = view_for_id(idString);
        const char* url = param(params, "arg1");
        if (view && url)
            webkit_web_view_download_uri(view->webView, url);
        respond_text(msg, view && url ? "OK" : "ERR bad args");
    } else if (!strcmp(method, "takePopupURL")) {
        char* url = service->pendingPopupURL;
        service->pendingPopupURL = NULL;
        respond_text(msg, url ? url : "");
        g_free(url);
    } else if (!strcmp(method, "key")) {
        /* Diagnostic/test path: inject a key into the focused page. */
        ServiceView* view = view_for_id(idString);
        if (view) {
            int down = atoi(param(params, "arg1") ? param(params, "arg1") : "1");
            int keycode = atoi(param(params, "arg2") ? param(params, "arg2") : "0");
            int keyval = atoi(param(params, "arg3") ? param(params, "arg3") : "0");
            int modifiers = atoi(param(params, "arg4") ? param(params, "arg4") : "0");
            view->inputFocused = TRUE;
            dispatch_key(view->id, down != 0, (guint)keycode, (guint)keyval, (guint)modifiers);
        }
        respond_text(msg, view ? "OK" : "ERR no view");
    } else if (!strcmp(method, "setPageCacheEnabled")) {
        webkit_settings_set_enable_page_cache(service->settings,
            arg_bool(param(params, "arg1"), FALSE));
        respond_text(msg, "OK");
    } else if (!strcmp(method, "setKeyboardVisible")) {
        ServiceView* view = view_for_id(idString);
        gboolean show = arg_bool(param(params, "arg1"), FALSE);
        if (view) {
            view->inputFocused = show;
            send_vkb_command(show ? 1 : 0, view->id);
        }
        respond_text(msg, view ? "OK" : "ERR no view");
    } else if (!strcmp(method, "setFocus") || !strcmp(method, "assignFocus") || !strcmp(method, "setActive")) {
        ServiceView* view = view_for_id(idString);
        if (view) {
            gboolean wanted = arg_bool(param(params, "arg1"), TRUE);
            if (wanted) {
                GHashTableIter iter;
                gpointer key, other;
                g_hash_table_iter_init(&iter, service->views);
                while (g_hash_table_iter_next(&iter, &key, &other)) {
                    if (other != view)
                        ((ServiceView*)other)->focused = FALSE;
                }
            }
            view->focused = wanted;
            if (view->wpeView) {
                if (view->focused)
                    wpe_view_focus_in(view->wpeView);
                else
                    wpe_view_focus_out(view->wpeView);
            }
            GString* value = g_string_new(NULL);
            g_string_append_printf(value, "{\"isFocused\":%s,\"webviewId\":%u}",
                view->focused ? "true" : "false", view->id);
            emit_web_event(view, "Focus", value->str);
            g_string_free(value, TRUE);
        }
        respond_text(msg, view ? "OK" : "ERR no view");
    } else if (!strcmp(method, "getState") || !strcmp(method, "getViewport") || !strcmp(method, "viewport")
        || !strcmp(method, "contentRectangle")) {
        ServiceView* view = view_for_id(idString);
        if (!view) {
            respond_text(msg, "ERR no view");
        } else {
            GString* json = g_string_new(NULL);
            if (!strcmp(method, "getState"))
                append_view_state(json, view);
            else
                g_string_append_printf(json, "{\"x\":%d,\"y\":%d,\"width\":%d,\"height\":%d}",
                    view->x, view->y, view->width, view->height);
            respond_json(msg, json);
            g_string_free(json, TRUE);
        }
    } else if (!strcmp(method, "state")) {
        GString* json = g_string_new("{\"views\":[");
        GHashTableIter iter;
        gpointer key, value;
        gboolean first = TRUE;
        g_hash_table_iter_init(&iter, service->views);
        while (g_hash_table_iter_next(&iter, &key, &value)) {
            if (!first)
                g_string_append_c(json, ',');
            first = FALSE;
            append_view_state(json, (ServiceView*)value);
        }
        g_string_append(json, "]}");
        respond_json(msg, json);
        g_string_free(json, TRUE);
    } else if (!strcmp(method, "getTitle")) {
        ServiceView* view = view_for_id(idString);
        respond_text(msg, view && webkit_web_view_get_title(view->webView) ? webkit_web_view_get_title(view->webView) : "");
    } else if (!strcmp(method, "getUrl") || !strcmp(method, "getLocation") || !strcmp(method, "location")) {
        ServiceView* view = view_for_id(idString);
        const char* uri = view ? webkit_web_view_get_uri(view->webView) : NULL;
        respond_text(msg, uri ? uri : "");
    } else if (!strcmp(method, "canGoBack") || !strcmp(method, "historyCanNavigateBack")) {
        ServiceView* view = view_for_id(idString);
        respond_text(msg, view && webkit_web_view_can_go_back(view->webView) ? "true" : "false");
    } else if (!strcmp(method, "canGoForward") || !strcmp(method, "historyCanNavigateForward")) {
        ServiceView* view = view_for_id(idString);
        respond_text(msg, view && webkit_web_view_can_go_forward(view->webView) ? "true" : "false");
    } else if (!strcmp(method, "getHistoryList")) {
        ServiceView* view = view_for_id(idString);
        if (!view) {
            respond_text(msg, "ERR no view");
        } else {
            GString* json = g_string_new("[");
            WebKitBackForwardList* list = webkit_web_view_get_back_forward_list(view->webView);
            guint length = list ? webkit_back_forward_list_get_length(list) : 0;
            for (guint i = 0; list && i < length; ++i) {
                WebKitBackForwardListItem* item = webkit_back_forward_list_get_nth_item(list, (gint)i);
                if (i)
                    g_string_append_c(json, ',');
                g_string_append(json, "{\"url\":");
                json_append_escaped(json, item ? webkit_back_forward_list_item_get_uri(item) : "");
                g_string_append(json, ",\"title\":");
                json_append_escaped(json, item ? webkit_back_forward_list_item_get_title(item) : "");
                g_string_append_c(json, '}');
            }
            g_string_append_c(json, ']');
            respond_json(msg, json);
            g_string_free(json, TRUE);
        }
    } else if (!strcmp(method, "historyPosition") || !strcmp(method, "getHistoryPosition")) {
        ServiceView* view = view_for_id(idString);
        if (!view) {
            respond_text(msg, "ERR no view");
        } else {
            WebKitBackForwardList* list = webkit_web_view_get_back_forward_list(view->webView);
            WebKitBackForwardListItem* current = list ? webkit_back_forward_list_get_current_item(list) : NULL;
            int position = 0;
            if (list && current) {
                guint length = webkit_back_forward_list_get_length(list);
                for (guint i = 0; i < length; ++i) {
                    if (webkit_back_forward_list_get_nth_item(list, (gint)i) == current) {
                        position = (int)i;
                        break;
                    }
                }
            }
            char value[16];
            snprintf(value, sizeof value, "%d", position);
            respond_text(msg, value);
        }
    } else if (!strcmp(method, "setHistoryPosition")) {
        ServiceView* view = view_for_id(idString);
        const char* index = param(params, "arg1");
        if (!view || !index) {
            respond_text(msg, "ERR bad args");
        } else {
            WebKitBackForwardList* list = webkit_web_view_get_back_forward_list(view->webView);
            WebKitBackForwardListItem* item = list ? webkit_back_forward_list_get_nth_item(list, atoi(index)) : NULL;
            if (item)
                webkit_web_view_go_to_back_forward_list_item(view->webView, item);
            respond_text(msg, item ? "OK" : "ERR no item");
        }
    } else if (!strcmp(method, "clearHistory") || !strcmp(method, "clearBackForwardList")
        || !strcmp(method, "removeForwardList")) {
        respond_text(msg, "OK");
    } else if (!strcmp(method, "findString")) {
        ServiceView* view = view_for_id(idString);
        const char* text = param(params, "arg1");
        gboolean forward = arg_bool(param(params, "arg2"), TRUE);
        if (!view) {
            respond_text(msg, "ERR no view");
        } else {
            WebKitFindController* find = webkit_web_view_get_find_controller(view->webView);
            if (!text || !*text) {
                webkit_find_controller_search_finish(find);
                g_free(view->findText);
                view->findText = NULL;
                view->findIndex = 0;
                view->findMatches = 0;
            } else if (view->findText && !strcmp(view->findText, text)) {
                if (forward) {
                    view->findIndex = view->findIndex + 1;
                    webkit_find_controller_search_next(find);
                } else {
                    view->findIndex = view->findIndex > 1 ? view->findIndex - 1 : 1;
                    webkit_find_controller_search_previous(find);
                }
            } else {
                g_free(view->findText);
                view->findText = g_strdup(text);
                view->findIndex = 1;
                webkit_find_controller_search(find, text,
                    WEBKIT_FIND_OPTIONS_CASE_INSENSITIVE | WEBKIT_FIND_OPTIONS_WRAP_AROUND,
                    G_MAXUINT);
            }
            respond_text(msg, "0");
        }
    } else if (!strcmp(method, "executeJavaScript")) {
        ServiceView* view = view_for_id(idString);
        const char* script = param(params, "arg1");
        if (!view || !script) {
            respond_text(msg, "ERR bad args");
        } else {
            JavaScriptRequest* request = g_new0(JavaScriptRequest, 1);
            request->view = view;
            request->resultID = ++service->nextJSResultID;
            webkit_web_view_evaluate_javascript(view->webView, script, -1, NULL, NULL, NULL,
                javascript_finished, request);
            char result[32];
            snprintf(result, sizeof result, "%u", request->resultID);
            respond_text(msg, result);
        }
    } else if (!strcmp(method, "setPropertyChangedEventsEnabled")) {
        ServiceView* view = view_for_id(idString);
        const char* value = param(params, "arg1");
        if (view) {
            if (value && value[0] == '[') {
                view->propertyEventsAll = FALSE;
                parse_name_list(value, view->propertyEvents);
            } else {
                view->propertyEventsAll = arg_bool(value, TRUE);
                g_hash_table_remove_all(view->propertyEvents);
            }
        }
        respond_text(msg, view ? "OK" : "ERR no view");
    } else if (!strcmp(method, "setAllPropertyChangedEventsEnabled")) {
        ServiceView* view = view_for_id(idString);
        if (view) {
            view->propertyEventsAll = arg_bool(param(params, "arg1"), TRUE);
            g_hash_table_remove_all(view->propertyEvents);
        }
        respond_text(msg, view ? "OK" : "ERR no view");
    } else if (!strcmp(method, "setPropertyChangedEventEnabled")) {
        ServiceView* view = view_for_id(idString);
        const char* name = param(params, "arg1");
        if (view && name) {
            view->propertyEventsAll = FALSE;
            if (arg_bool(param(params, "arg2"), TRUE))
                g_hash_table_add(view->propertyEvents, g_strdup(name));
            else
                g_hash_table_remove(view->propertyEvents, name);
        }
        respond_text(msg, view ? "OK" : "ERR no view");
    } else if (!strcmp(method, "setWebEventsEnabled")) {
        ServiceView* view = view_for_id(idString);
        const char* value = param(params, "arg1");
        if (view) {
            if (value && value[0] == '[') {
                view->webEventsAll = FALSE;
                parse_name_list(value, view->webEvents);
            } else {
                view->webEventsAll = arg_bool(value, TRUE);
                g_hash_table_remove_all(view->webEvents);
            }
        }
        respond_text(msg, view ? "OK" : "ERR no view");
    } else if (!strcmp(method, "setWebEventEnabled")) {
        ServiceView* view = view_for_id(idString);
        const char* name = param(params, "arg1");
        if (view && name) {
            view->webEventsAll = FALSE;
            if (arg_bool(param(params, "arg2"), TRUE))
                g_hash_table_add(view->webEvents, g_strdup(name));
            else
                g_hash_table_remove(view->webEvents, name);
        }
        respond_text(msg, view ? "OK" : "ERR no view");
    } else if (!strcmp(method, "eventNames")) {
        respond_text(msg, "[\"Created\",\"Destroyed\",\"Focus\","
            "\"DocumentLoadStarted\",\"DocumentLoadCommitted\",\"DocumentLoadFinished\",\"DocumentLoadFailed\","
            "\"LocationChange\",\"PropertyCanGoBackEvent\",\"PropertyCanGoForwardEvent\","
            "\"PropertyLoadProgressEvent\",\"PropertyLocationEvent\",\"PropertyTitleEvent\","
            "\"PropertyViewportEvent\",\"PropertyVisibleEvent\",\"JavaScriptResult\"]");
    } else if (!strcmp(method, "snapshot") || !strcmp(method, "getSnapshot")) {
        ServiceView* view = view_for_id(idString);
        if (!view) {
            respond_text(msg, "ERR no view");
        } else {
            gchar* path = g_strdup_printf("%s/bb10-engine-snapshot-%u.png", g_get_tmp_dir(), view->id);
            SnapshotRequest* request = g_new0(SnapshotRequest, 1);
            request->loop = g_main_loop_new(NULL, FALSE);
            webkit_web_view_get_snapshot(view->webView, WEBKIT_SNAPSHOT_REGION_VISIBLE,
                WEBKIT_SNAPSHOT_OPTIONS_NONE, NULL, snapshot_finished, request);
            g_main_loop_run(request->loop);
            gboolean ok = FALSE;
            if (request->image) {
                GBytes* bytes = webkit_image_as_bytes(request->image);
                ok = write_png(path, bytes, webkit_image_get_width(request->image),
                    webkit_image_get_height(request->image), webkit_image_get_stride(request->image));
                g_bytes_unref(bytes);
                g_object_unref(request->image);
            }
            g_clear_error(&request->error);
            g_main_loop_unref(request->loop);
            g_free(request);
            if (ok)
                respond_text(msg, path);
            else
                respond_text(msg, "ERR snapshot");
            g_free(path);
        }
    } else if (!strcmp(method, "setZOrder")) {
        ServiceView* view = view_for_id(idString);
        int zorder = atoi(param(params, "arg1") ? param(params, "arg1") : "0");
        if (view && view->wpeView) {
            /* The stock chrome sets its own WebView background to opaque
             * white, so pages must be ABOVE the chrome window (the shell asks
             * for z-order 1).  The navbar lives in the 30 px strip the page
             * window does not cover, and the shell resizes the page when the
             * URL bar expands. */
            if (WPEToplevel* toplevel = wpe_view_get_toplevel(view->wpeView))
                wpe_toplevel_bb10_set_zorder(toplevel, zorder);
            g_printerr("bb10-engine: view %u z-order %d\n", view->id, zorder);
        }
        respond_text(msg, view ? "OK" : "ERR no view");
    } else if (!strcmp(method, "setWindowPosition")) {
        ServiceView* view = view_for_id(idString);
        if (!view || !view->wpeView) {
            respond_text(msg, "ERR no view");
        } else {
            int x = atoi(param(params, "arg1") ? param(params, "arg1") : "0");
            int y = atoi(param(params, "arg2") ? param(params, "arg2") : "0");
            if (WPEToplevel* toplevel = wpe_view_get_toplevel(view->wpeView))
                wpe_toplevel_bb10_set_position(toplevel, x, y);
            respond_text(msg, "OK");
        }
    } else if (!strcmp(method, "syncWindow")) {
        ServiceView* view = view_for_id(idString);
        if (!view || !view->wpeView) {
            respond_text(msg, "ERR no view");
        } else {
            WPEToplevel* toplevel = wpe_view_get_toplevel(view->wpeView);
            screen_window_t window = toplevel && WPE_IS_TOPLEVEL_BB10(toplevel)
                ? (screen_window_t)wpe_toplevel_bb10_get_window(toplevel) : NULL;
            if (!window) {
                respond_text(msg, "ERR no window");
            } else {
                int size[2] = { view->width, view->height };
                int origin[2] = { 0, 0 };
                screen_set_window_property_iv(window, SCREEN_PROPERTY_SIZE, size);
                screen_set_window_property_iv(window, SCREEN_PROPERTY_BUFFER_SIZE, size);
                screen_set_window_property_iv(window, SCREEN_PROPERTY_SOURCE_POSITION, origin);
                screen_set_window_property_iv(window, SCREEN_PROPERTY_SOURCE_SIZE, size);
                screen_set_window_property_iv(window, SCREEN_PROPERTY_VIEWPORT_POSITION, origin);
                screen_set_window_property_iv(window, SCREEN_PROPERTY_VIEWPORT_SIZE, size);
                int selfLayout = 1;
                screen_set_window_property_iv(window, SCREEN_PROPERTY_SELF_LAYOUT, &selfLayout);
                /* Keep the page window hittable: page input is routed by the
                 * page window's own Screen context.  TEST (0) lets the chrome
                 * decline touches that fall on its hole. */
                int sensitivity = SCREEN_SENSITIVITY_TEST;
                screen_set_window_property_iv(window, SCREEN_PROPERTY_SENSITIVITY, &sensitivity);
                gboolean visible = view->visible ? TRUE : FALSE;
                int visibleValue = visible ? 1 : 0;
                screen_set_window_property_iv(window, SCREEN_PROPERTY_VISIBLE, &visibleValue);
                g_printerr("bb10-engine: view %u syncWindow source/viewport %dx%d\n",
                    view->id, view->width, view->height);
                respond_text(msg, "OK");
            }
        }
    } else if (!strcmp(method, "viewInfo")) {
        ServiceView* view = view_for_id(idString);
        if (!view) {
            respond_text(msg, "ERR no view");
        } else {
            GString* json = g_string_new("{");
            g_string_append_printf(json,
                "\"id\":%u,\"group\":\"%s\",\"x\":%d,\"y\":%d,\"width\":%d,\"height\":%d,"
                "\"visibleFlag\":%s,\"focused\":%s",
                view->id, view->groupName ? view->groupName : "", view->x, view->y,
                view->width, view->height, view->visible ? "true" : "false",
                view->focused ? "true" : "false");
            if (view->wpeView) {
                g_string_append_printf(json,
                    ",\"wpeVisible\":%d,\"wpeMapped\":%d,\"wpeSize\":[%d,%d]",
                    wpe_view_get_visible(view->wpeView), wpe_view_get_mapped(view->wpeView),
                    wpe_view_get_width(view->wpeView), wpe_view_get_height(view->wpeView));
            }
            if (view->wpeView) {
                if (WPEToplevel* toplevel = wpe_view_get_toplevel(view->wpeView)) {
                    if (WPE_IS_TOPLEVEL_BB10(toplevel)) {
                        screen_window_t window = (screen_window_t)wpe_toplevel_bb10_get_window(toplevel);
                        g_string_append_printf(json, ",\"window\":%s,\"renderCount\":%" G_GUINT64_FORMAT,
                            window ? "true" : "false", wpe_toplevel_bb10_get_render_count(toplevel));
                        if (window) {
                            char group[256] = "";
                            char idString[128] = "";
                            char klass[128] = "";
                            int owner = -1, position[2] = { 0, 0 }, size[2] = { 0, 0 };
                            int bufferSize[2] = { 0, 0 };
                            int visible = -1, zorder = 0, sensitivity = -1, format = 0, usage = 0;
                            int clipPosition[2] = { 0, 0 }, clipSize[2] = { 0, 0 };
                            int sourcePosition[2] = { 0, 0 }, sourceSize[2] = { 0, 0 };
                            int viewportPosition[2] = { 0, 0 }, viewportSize[2] = { 0, 0 };
                            int globalAlpha = 0, alphaMode = 0, floating = 0, selfLayout = 0;
                            screen_get_window_property_iv(window, SCREEN_PROPERTY_CLIP_POSITION, clipPosition);
                            screen_get_window_property_iv(window, SCREEN_PROPERTY_CLIP_SIZE, clipSize);
                            screen_get_window_property_iv(window, SCREEN_PROPERTY_SOURCE_POSITION, sourcePosition);
                            screen_get_window_property_iv(window, SCREEN_PROPERTY_SOURCE_SIZE, sourceSize);
                            screen_get_window_property_iv(window, SCREEN_PROPERTY_VIEWPORT_POSITION, viewportPosition);
                            screen_get_window_property_iv(window, SCREEN_PROPERTY_VIEWPORT_SIZE, viewportSize);
                            screen_get_window_property_iv(window, SCREEN_PROPERTY_GLOBAL_ALPHA, &globalAlpha);
                            screen_get_window_property_iv(window, SCREEN_PROPERTY_ALPHA_MODE, &alphaMode);
                            screen_get_window_property_iv(window, SCREEN_PROPERTY_FLOATING, &floating);
                            screen_get_window_property_iv(window, SCREEN_PROPERTY_SELF_LAYOUT, &selfLayout);
                            screen_get_window_property_cv(window, SCREEN_PROPERTY_GROUP,
                                sizeof group, group);
                            screen_get_window_property_cv(window, SCREEN_PROPERTY_ID_STRING,
                                sizeof idString, idString);
                            screen_get_window_property_cv(window, SCREEN_PROPERTY_CLASS,
                                sizeof klass, klass);
                            screen_get_window_property_iv(window, SCREEN_PROPERTY_OWNER_PID, &owner);
                            screen_get_window_property_iv(window, SCREEN_PROPERTY_POSITION, position);
                            screen_get_window_property_iv(window, SCREEN_PROPERTY_SIZE, size);
                            screen_get_window_property_iv(window, SCREEN_PROPERTY_BUFFER_SIZE, bufferSize);
                            screen_get_window_property_iv(window, SCREEN_PROPERTY_VISIBLE, &visible);
                            screen_get_window_property_iv(window, SCREEN_PROPERTY_ZORDER, &zorder);
                            screen_get_window_property_iv(window, SCREEN_PROPERTY_SENSITIVITY, &sensitivity);
                            screen_get_window_property_iv(window, SCREEN_PROPERTY_FORMAT, &format);
                            screen_get_window_property_iv(window, SCREEN_PROPERTY_USAGE, &usage);
                            GString* escaped = g_string_new(NULL);
                            json_append_escaped(escaped, group);
                            g_string_append_printf(json, ",\"screenGroup\":%s,\"screenId\":", escaped->str);
                            g_string_free(escaped, TRUE);
                            escaped = g_string_new(NULL);
                            json_append_escaped(escaped, idString);
                            g_string_append(json, escaped->str);
                            g_string_free(escaped, TRUE);
                            g_string_append_printf(json,
                                ",\"screenClass\":\"%s\",\"owner\":%d,"
                                "\"screenPos\":[%d,%d],\"screenSize\":[%d,%d],"
                                "\"bufferSize\":[%d,%d],\"screenVisible\":%d,"
                                "\"screenZ\":%d,\"sensitivity\":%d,\"format\":%d,\"usage\":%d",
                                klass, owner, position[0], position[1], size[0], size[1],
                                bufferSize[0], bufferSize[1], visible, zorder, sensitivity,
                                format, usage);
                            g_string_append_printf(json,
                                ",\"clipPos\":[%d,%d],\"clipSize\":[%d,%d],"
                                "\"sourcePos\":[%d,%d],\"sourceSize\":[%d,%d],"
                                "\"viewportPos\":[%d,%d],\"viewportSize\":[%d,%d],"
                                "\"globalAlpha\":%d,\"alphaMode\":%d,\"floating\":%d,"
                                "\"selfLayout\":%d",
                                clipPosition[0], clipPosition[1], clipSize[0], clipSize[1],
                                sourcePosition[0], sourcePosition[1], sourceSize[0], sourceSize[1],
                                viewportPosition[0], viewportPosition[1], viewportSize[0], viewportSize[1],
                                globalAlpha, alphaMode, floating, selfLayout);
                            g_printerr("bb10-engine: view %u screen group='%s' pos=%d,%d "
                                       "size=%dx%d visible=%d z=%d pid=%d\n",
                                view->id, group, position[0], position[1], size[0], size[1],
                                visible, zorder, owner);
                        }
                    } else
                        g_string_append(json, ",\"window\":\"not-bb10\"");
                }
            }
            g_string_append_c(json, '}');
            respond_json(msg, json);
            g_string_free(json, TRUE);
        }
    } else if (!strcmp(method, "zOrder")) {
        ServiceView* view = view_for_id(idString);
        int zorder = 0;
        if (view && view->wpeView) {
            if (WPEToplevel* toplevel = wpe_view_get_toplevel(view->wpeView))
                zorder = wpe_toplevel_bb10_get_zorder(toplevel);
        }
        char result[16];
        snprintf(result, sizeof result, "%d", zorder);
        respond_text(msg, result);
    } else if (!strcmp(method, "setSensitivity")) {
        ServiceView* view = view_for_id(idString);
        const char* mode = param(params, "arg1");
        if (view && view->wpeView) {
            /* The shell asks for NEVER while the chrome has focus.  The page
             * window must stay hittable, otherwise its own Screen context can
             * never receive page touches (the chrome content area is a hole,
             * not a touch surface). */
            if (WPEToplevel* toplevel = wpe_view_get_toplevel(view->wpeView)) {
                /* Do not let the shell disable the page window's input: the
                 * page is the only surface that receives page touches.  Hide
                 * the view instead when an overlay covers it. */
                const char* effective = mode;
                if (!effective || !strcmp(effective, "SensitivityNever"))
                    effective = "SensitivityTest";
                wpe_toplevel_bb10_set_sensitivity(toplevel, effective);
                g_printerr("bb10-engine: view %u sensitivity %s (requested %s)\n",
                    view->id, effective, mode ? mode : "");
            }
        }
        respond_text(msg, view ? "OK" : "ERR no view");
    } else if (!strcmp(method, "log")) {
        const char* value = param(params, "value");
        if (value)
            g_printerr("bb10-engine: client log: %s\n", value);
        respond_text(msg, "OK");
    } else if (!strcmp(method, "setDevicePixelRatio")) {
        ServiceView* view = view_for_id(idString);
        if (view) {
            const char* value = param(params, "arg1");
            view->devicePixelRatio = value ? g_ascii_strtod(value, NULL) : 1.0;
        }
        respond_text(msg, view ? "OK" : "ERR no view");
    } else if (!strcmp(method, "setEnableConsoleLogging")) {
        webkit_settings_set_enable_write_console_messages_to_stdout(service->settings,
            arg_bool(param(params, "arg1"), TRUE));
        respond_text(msg, "OK");
    } else if (!strcmp(method, "setAllowWebInspection")) {
        webkit_settings_set_enable_developer_extras(service->settings,
            arg_bool(param(params, "arg1"), FALSE));
        respond_text(msg, "OK");
    } else if (!strcmp(method, "createTouchInputSession")) {
        ServiceView* view = view_for_id(idString);
        if (view) {
            view->touchSessionActive = TRUE;
            // The stock platform gives the page input focus for its touch
            // session; do the same on the BB10 Screen window.
            if (view->wpeView) {
                if (WPEToplevel* toplevel = wpe_view_get_toplevel(view->wpeView)) {
                    if (WPE_IS_TOPLEVEL_BB10(toplevel)) {
                        screen_window_t window = (screen_window_t)wpe_toplevel_bb10_get_window(toplevel);
                        if (window) {
                            int focus = 1;
                            int rc = screen_set_window_property_iv(window, SCREEN_PROPERTY_FOCUS, &focus);
                            int readback = -1;
                            screen_get_window_property_iv(window, SCREEN_PROPERTY_FOCUS, &readback);
                            g_printerr("bb10-engine: touch session focus rc=%d readback=%d\n", rc, readback);
                        }
                    }
                }
            }
        }
        respond_text(msg, view ? "OK" : "ERR no view");
    } else if (!strcmp(method, "destroyTouchInputSession")) {
        ServiceView* view = view_for_id(idString);
        if (view) {
            view->touchSessionActive = FALSE;
            if (view->wpeView) {
                if (WPEToplevel* toplevel = wpe_view_get_toplevel(view->wpeView)) {
                    if (WPE_IS_TOPLEVEL_BB10(toplevel)) {
                        screen_window_t window = (screen_window_t)wpe_toplevel_bb10_get_window(toplevel);
                        if (window) {
                            int focus = 0;
                            screen_set_window_property_iv(window, SCREEN_PROPERTY_FOCUS, &focus);
                        }
                    }
                }
            }
        }
        respond_text(msg, view ? "OK" : "ERR no view");
    } else if (!strcmp(method, "setEnableInputNotifications")) {
        ServiceView* view = view_for_id(idString);
        if (view)
            view->inputNotifications = arg_bool(param(params, "arg1"), FALSE);
        respond_text(msg, view ? "OK" : "ERR no view");
    } else if (!strcmp(method, "setCanFocusOffscreen")) {
        ServiceView* view = view_for_id(idString);
        if (view)
            view->canFocusOffscreen = arg_bool(param(params, "arg1"), FALSE);
        respond_text(msg, view ? "OK" : "ERR no view");
    } else if (!strcmp(method, "setAlwaysShowKeyboardOnFocus")) {
        ServiceView* view = view_for_id(idString);
        if (view)
            view->keyboardOnFocus = arg_bool(param(params, "arg1"), FALSE);
        respond_text(msg, view ? "OK" : "ERR no view");
    } else if (!strcmp(method, "setMouseTriggerBox")) {
        respond_text(msg, "OK");
    } else if (!strcmp(method, "setBackgroundColor")) {
        ServiceView* view = view_for_id(idString);
        const char* value = param(params, "arg1");
        if (view && value) {
            char color[16];
            snprintf(color, sizeof color, "#%06x", (unsigned)(g_ascii_strtoull(value, NULL, 10) & 0xFFFFFF));
            WebKitColor webkitColor;
            if (webkit_color_parse(&webkitColor, color))
                webkit_web_view_set_background_color(view->webView, &webkitColor);
        }
        respond_text(msg, view ? "OK" : "ERR no view");
    } else if (!strcmp(method, "setZoom") || !strcmp(method, "animateZoomBy")) {
        ServiceView* view = view_for_id(idString);
        const char* value = param(params, "arg1");
        if (view && value)
            webkit_web_view_set_zoom_level(view->webView, g_ascii_strtod(value, NULL));
        respond_text(msg, view ? "OK" : "ERR no view");
    } else if (!strcmp(method, "scrollPosition") || !strcmp(method, "getScrollPosition")) {
        respond_text(msg, "{\"x\":0,\"y\":0}");
    } else if (!strcmp(method, "scale")) {
        respond_text(msg, "1.0");
    } else if (!strcmp(method, "setUserAgent")) {
        ServiceView* view = view_for_id(idString);
        const char* value = param(params, "arg1");
        if (view && value)
            webkit_settings_set_user_agent(service->settings, value);
        respond_text(msg, view ? "OK" : "ERR no view");
    } else if (!strcmp(method, "userAgent")) {
        const char* agent = webkit_settings_get_user_agent(service->settings);
        respond_text(msg, agent ? agent : "");
    } else if (!strcmp(method, "jsScreenWindowHandle")) {
        respond_text(msg, "0");
    } else if (!strcmp(method, "sensitivity")) {
        respond_text(msg, "SensitivityTest");
    } else if (!strcmp(method, "zOrder")) {
        respond_text(msg, "0");
    } else if (!strcmp(method, "pageType")) {
        respond_text(msg, "normal");
    } else if (!strcmp(method, "suggestedFilename")) {
        respond_text(msg, "");
    } else if (!strcmp(method, "isScreenReaderEnabled")) {
        respond_text(msg, "false");
    } else if (!strcmp(method, "mixedContentPolicy")) {
        respond_text(msg, "NoOverride");
    } else if (!strcmp(method, "getSSLCertificateDetails")) {
        respond_text(msg, "{}");
    } else if (!strcmp(method, "cleanupSSLCertificateDetails")) {
        respond_text(msg, "OK");
    } else if (!strcmp(method, "cancelSelection") || !strcmp(method, "cancelContextMenu")
        || !strcmp(method, "notifyContextMenuCancelled") || !strcmp(method, "cancelVibration")
        || !strcmp(method, "requestPointerUnlock") || !strcmp(method, "printToStdout")
        || !strcmp(method, "printToStderr")) {
        respond_text(msg, "OK");
    } else if (!strcmp(method, "setEnableJavaScript") || !strcmp(method, "setEnableJavascript")) {
        webkit_settings_set_enable_javascript(service->settings, arg_bool(param(params, "arg1"), TRUE));
        respond_text(msg, "OK");
    } else if (!strcmp(method, "dumpPpm")) {
        ServiceView* view = view_for_id(idString);
        if (!view) {
            respond_text(msg, "ERR no view");
        } else {
            gchar* path = g_strdup_printf("%s/bb10-engine-view-%u.ppm", g_get_tmp_dir(), view->id);
            gboolean ok = FALSE;
            if (view->wpeView) {
                if (WPEToplevel* toplevel = wpe_view_get_toplevel(view->wpeView))
                    ok = wpe_toplevel_bb10_dump_ppm(toplevel, path);
            }
            respond_text(msg, ok ? path : "ERR dump");
            g_free(path);
        }
    } else if (!strcmp(method, "captureDisplay")) {
        gchar* path = g_strdup_printf("%s/bb10-engine-display.ppm", g_get_tmp_dir());
        gboolean ok = wpe_display_bb10_capture_display(service->display, path);
        respond_text(msg, ok ? path : "ERR capture");
        g_free(path);
    } else if (!strcmp(method, "createFadeColorWindow")) {
        respond_text(msg, "0");
    } else if (!strcmp(method, "createTouchInputSession") || !strcmp(method, "destroyTouchInputSession")
        || !strcmp(method, "applicationBackButtonEvent") || !strcmp(method, "openWindowResponse")
        || !strncmp(method, "notify", 6)) {
        respond_text(msg, "OK");
    } else if (!strncmp(method, "set", 3) || !strncmp(method, "enable", 6)) {
        /* Screen, input, settings and policy setters that have no headless
         * meaning yet.  Keep the shell's startup path working. */
        respond_text(msg, "OK");
    } else if (!strcmp(method, "clearCache") || !strcmp(method, "clearCookies")
        || !strcmp(method, "clearLocalStorage") || !strcmp(method, "clearDatabases")
        || !strcmp(method, "clearWebFileSystem") || !strcmp(method, "clearCredentials")
        || !strcmp(method, "clearHSTSPolicies") || !strcmp(method, "clearAutofillData")) {
        respond_text(msg, "OK");
    } else if (!strcmp(method, "knownSSLCertificates") || !strcmp(method, "knownSSLCertificate")) {
        respond_text(msg, "[]");
    } else if (!strcmp(method, "getSecurityInfo")) {
        ServiceView* view = view_for_id(idString);
        if (!view) {
            respond_text(msg, "ERR no view");
        } else {
            const char* uri = webkit_web_view_get_uri(view->webView);
            gboolean secure = uri && g_str_has_prefix(uri, "https://");
            GString* json = g_string_new(NULL);
            g_string_append_printf(json,
                "{\"type\":\"%s\",\"connectionInfo\":{\"domain\":",
                secure ? "SecureFull" : "SecureNone");
            if (uri) {
                GUri* parsed = g_uri_parse(uri, G_URI_FLAGS_NONE, NULL);
                const char* host = parsed ? g_uri_get_host(parsed) : "";
                json_append_escaped(json, host ? host : "");
                if (parsed)
                    g_uri_unref(parsed);
            } else
                json_append_escaped(json, "");
            g_string_append(json,
                ",\"certificateAuthority\":\"\",\"siteOwnership\":\"\","
                "\"certificateInfo\":{\"certificates\":[]}}}");
            respond_json(msg, json);
            g_string_free(json, TRUE);
        }
    } else if (!strcmp(method, "setDevicePixelRatio") || !strcmp(method, "setDefaultTextEncoding")
        || !strcmp(method, "setEnableCookies") || !strcmp(method, "setEnableWebRTC")
        || !strcmp(method, "setEnablePlugins") || !strcmp(method, "setEnableDiskCache")
        || !strcmp(method, "setEnableTextAutosizing") || !strcmp(method, "setEnableSpatialNavigation")
        || !strcmp(method, "setAllowWebInspection") || !strcmp(method, "setEnableInputNotifications")
        || !strcmp(method, "setAlwaysShowKeyboardOnFocus") || !strcmp(method, "setCanFocusOffscreen")
        || !strcmp(method, "setZOrder") || !strcmp(method, "setSensitivity")
        || !strcmp(method, "setPopupWebView")
        || !strcmp(method, "setEnableFormAutofill") || !strcmp(method, "setEnableCredentialAutofill")
        || !strcmp(method, "setEnableCrossSiteXHR") || !strcmp(method, "setEnableDoNotTrack")
        || !strcmp(method, "setEnableLocalAccessToAllCookies") || !strcmp(method, "setEnableSSLv3")
        || !strcmp(method, "setEnableDialogRequestedEvents") || !strcmp(method, "setEnableConsoleLogging")
        || !strcmp(method, "setPrivateBrowsing") || !strcmp(method, "setKeyboardVisible")
        || !strcmp(method, "setApplicationOrientation") || !strcmp(method, "notifyApplicationOrientationDone")) {
        respond_text(msg, "OK");
    } else {
        /* The stock shell calls many optional webview.* methods
         * (setZOrder, setDevicePixelRatio, setEnablePlugins, ...) on page
         * views.  They are fire-and-forget: returning an error would throw
         * in the bridge and abort the caller (which broke the chrome UI and
         * its viewport setup).  Treat them as accepted no-ops and log each
         * name once so missing functionality is visible. */
        if (!g_hash_table_contains(service->warnedMethods, method)) {
            g_hash_table_add(service->warnedMethods, g_strdup(method));
            g_printerr("bb10-engine: no-op method %s\n", method);
        }
        respond_text(msg, "OK");
    }

    g_hash_table_unref(params);
}

static void health_handler(SoupServer* server, SoupServerMessage* msg, const char* path,
    GHashTable* query, gpointer userData)
{
    UNUSED_PARAM(server);
    UNUSED_PARAM(path);
    UNUSED_PARAM(query);
    UNUSED_PARAM(userData);
    char body[128];
    snprintf(body, sizeof body, "{\"ok\":true,\"pid\":%d,\"views\":%u}",
        (int)getpid(), g_hash_table_size(service->views));
    respond(msg, SOUP_STATUS_OK, "application/json", body);
}

static void state_handler(SoupServer* server, SoupServerMessage* msg, const char* path,
    GHashTable* query, gpointer)
{
    UNUSED_PARAM(server);
    UNUSED_PARAM(path);
    if (!token_is_valid(param(query, "token"))) {
        respond(msg, SOUP_STATUS_FORBIDDEN, "text/plain", "ERR forbidden");
        return;
    }
    GString* json = g_string_new("{\"views\":[");
    GHashTableIter iter;
    gpointer key, value;
    gboolean first = TRUE;
    g_hash_table_iter_init(&iter, service->views);
    while (g_hash_table_iter_next(&iter, &key, &value)) {
        if (!first)
            g_string_append_c(json, ',');
        first = FALSE;
        append_view_state(json, (ServiceView*)value);
    }
    g_string_append(json, "]}");
    respond_json(msg, json);
    g_string_free(json, TRUE);
}

static void websocket_closed(SoupWebsocketConnection* connection, gpointer)
{
    service->clients = g_list_remove(service->clients, connection);
    g_object_unref(connection);
}

#define MAX_TOUCH_POINTS 5

static gboolean touch_fling_tick(gpointer userData);
static void send_touch_scroll(ServiceView* view, double dx, double dy, gboolean stop, double x, double y);

static void cancel_long_press(ServiceView* view)
{
    if (view && view->longPressTimer) {
        g_source_remove(view->longPressTimer);
        view->longPressTimer = 0;
    }
}

static void touch_stop_fling(ServiceView* view, gboolean sendStop)
{
    if (!view)
        return;
    if (view->touchFlingTimer) {
        g_source_remove(view->touchFlingTimer);
        view->touchFlingTimer = 0;
        if (sendStop)
            send_touch_scroll(view, 0, 0, TRUE, view->lastTouchX, view->lastTouchY);
    }
    view->touchFlingVX = 0;
    view->touchFlingVY = 0;
}

static void send_touch_scroll(ServiceView* view, double dx, double dy, gboolean stop, double x, double y)
{
    if (!view || !view->wpeView)
        return;
    guint32 time = (guint32)(g_get_monotonic_time() / 1000);
    WPEEvent* event = wpe_event_scroll_new(view->wpeView, WPE_INPUT_SOURCE_TOUCHSCREEN,
        time, (WPEModifiers)0, dx, dy, TRUE, stop, x, y);
    if (!event)
        return;
    wpe_view_event(view->wpeView, event);
    wpe_event_unref(event);
}

static void send_touch_pointer_button(ServiceView* view, gboolean down, double x, double y)
{
    if (!view || !view->wpeView)
        return;
    guint32 time = (guint32)(g_get_monotonic_time() / 1000);
    WPEEvent* event = wpe_event_pointer_button_new(
        down ? WPE_EVENT_POINTER_DOWN : WPE_EVENT_POINTER_UP,
        view->wpeView, WPE_INPUT_SOURCE_TOUCHSCREEN, time,
        down ? (WPEModifiers)WPE_MODIFIER_POINTER_BUTTON1 : (WPEModifiers)0,
        1, x, y, down ? 1 : 0);
    if (!event)
        return;
    wpe_view_event(view->wpeView, event);
    wpe_event_unref(event);
}

/* Forward a real DOM touch event through the WPE UI process.  The WPE gesture
 * controller is disabled in direct-touch mode so these events only feed the
 * page's TouchEvent handlers; single-finger scrolling and taps are handled
 * immediately in this file. */
static void send_dom_touch(ServiceView* view, WPEEventType type, guint32 sequence, double x, double y)
{
    if (!view || !view->wpeView)
        return;
    guint32 time = (guint32)(g_get_monotonic_time() / 1000);
    WPEEvent* event = wpe_event_touch_new(type, view->wpeView,
        WPE_INPUT_SOURCE_TOUCHSCREEN, time, (WPEModifiers)0, sequence, x, y);
    if (!event)
        return;
    wpe_view_event(view->wpeView, event);
    wpe_event_unref(event);
}

static int active_touch_count(ServiceView* view)
{
    int count = 0;
    for (int i = 0; i < MAX_TOUCH_POINTS; ++i) {
        if (view->touches[i].active)
            ++count;
    }
    return count;
}

static int find_touch_slot(ServiceView* view, guint32 id, gboolean create)
{
    int freeSlot = -1;
    for (int i = 0; i < MAX_TOUCH_POINTS; ++i) {
        if (view->touches[i].active && view->touches[i].id == id)
            return i;
        if (!view->touches[i].active && freeSlot < 0)
            freeSlot = i;
    }
    return create ? freeSlot : -1;
}

static void remove_touch_slot(ServiceView* view, guint32 id)
{
    int slot = find_touch_slot(view, id, FALSE);
    if (slot >= 0)
        memset(&view->touches[slot], 0, sizeof(view->touches[slot]));
}

static gboolean pinch_points(ServiceView* view, double* distance)
{
    double x[2] = { 0, 0 }, y[2] = { 0, 0 };
    int found = 0;
    for (int i = 0; i < MAX_TOUCH_POINTS && found < 2; ++i) {
        if (!view->touches[i].active)
            continue;
        x[found] = view->touches[i].x;
        y[found] = view->touches[i].y;
        ++found;
    }
    if (found < 2)
        return FALSE;
    *distance = hypot(x[1] - x[0], y[1] - y[0]);
    return TRUE;
}

static void apply_pinch(ServiceView* view)
{
    double distance = 0;
    if (!pinch_points(view, &distance) || view->pinchStartDistance <= 1.0)
        return;
    double ratio = distance / view->pinchStartDistance;
    double magnification = view->pinchStartMagnification * ratio;
    if (magnification < 1.0)
        magnification = 1.0;
    if (magnification > 4.0)
        magnification = 4.0;
    webkit_web_view_set_magnification(view->webView, magnification);
}

static void long_press_select_word(ServiceView* view, double physicalX, double physicalY)
{
    double zoom = webkit_web_view_get_zoom_level(view->webView);
    if (zoom <= 0)
        zoom = 1.0;
    double mag = webkit_web_view_get_magnification(view->webView);
    if (mag <= 0)
        mag = 1.0;
    double layoutWidth = view->width > 0 ? view->width / zoom : 390.0;
    double layoutHeight = view->height > 0 ? view->height / zoom : 390.0;
    double cssX = layoutWidth / 2.0 + (physicalX - view->width / 2.0) / (zoom * mag);
    double cssY = layoutHeight / 2.0 + (physicalY - view->height / 2.0) / (zoom * mag);
    char* script = g_strdup_printf(
        "(function(){"
        "var x=%.2f,y=%.2f;"
        "var e=document.elementFromPoint(x,y);"
        "try{"
        "if(e&&(e.tagName==='INPUT'||e.tagName==='TEXTAREA')){e.focus();if(e.setSelectionRange){var s=e.selectionStart||0;var v=e.value||'';var a=v.lastIndexOf(' ',s-1)+1;var b=v.indexOf(' ',s);if(b<0)b=v.length;e.setSelectionRange(a,b);return;}}"
        "var r=document.caretRangeFromPoint?document.caretRangeFromPoint(x,y):null;"
        "if(!r)return;"
        "var range=document.createRange();"
        "range.setStart(r.startContainer,r.startOffset);range.collapse(true);"
        "try{range.expand('word');}catch(err){}"
        "var sel=window.getSelection();sel.removeAllRanges();sel.addRange(range);"
        "}catch(err){}"
        "})();", cssX, cssY);
    webkit_web_view_evaluate_javascript(view->webView, script, -1, NULL, NULL, NULL, NULL, NULL);
    g_free(script);
}

static gboolean long_press_timeout(gpointer userData)
{
    guint viewID = GPOINTER_TO_UINT(userData);
    ServiceView* view = service ? (ServiceView*)g_hash_table_lookup(service->views,
        GUINT_TO_POINTER(viewID)) : NULL;
    if (!view) {
        return G_SOURCE_REMOVE;
    }
    view->longPressTimer = 0;
    if (!view->touchActive || view->touchMoved || active_touch_count(view) != 1)
        return G_SOURCE_REMOVE;
    int slot = -1;
    for (int i = 0; i < MAX_TOUCH_POINTS; ++i) {
        if (view->touches[i].active) { slot = i; break; }
    }
    if (slot < 0)
        return G_SOURCE_REMOVE;
    view->longPressFired = TRUE;
    touch_stop_fling(view, TRUE);
    long_press_select_word(view, view->touches[slot].x, view->touches[slot].y);
    return G_SOURCE_REMOVE;
}

static void dispatch_touch(ServiceView* view, int kind, guint32 sequence, double x, double y)
{
    if (!view || !view->wpeView)
        return;
    gint64 now = g_get_monotonic_time() / 1000;
    if (kind == 0) {
        if (sequence == 0)
            sequence = 1;
        wpe_view_focus_in(view->wpeView);
        int slot = find_touch_slot(view, sequence, TRUE);
        if (slot < 0)
            return;
        if (view->touches[slot].active) {
            /* duplicate down for the same id: treat as a move */
        } else {
            view->touches[slot].active = TRUE;
            view->touches[slot].id = sequence;
            view->touches[slot].x = x;
            view->touches[slot].y = y;
            view->touches[slot].startX = x;
            view->touches[slot].startY = y;
        }
        send_dom_touch(view, WPE_EVENT_TOUCH_DOWN, sequence, x, y);

        int count = active_touch_count(view);
        if (count >= 2) {
            cancel_long_press(view);
            touch_stop_fling(view, TRUE);
            if (view->touchActive && view->touchMoved)
                send_touch_scroll(view, 0, 0, TRUE, view->lastTouchX, view->lastTouchY);
            view->touchActive = FALSE;
            view->touchMoved = FALSE;
            view->longPressFired = FALSE;
            double distance = 0;
            if (pinch_points(view, &distance)) {
                view->pinchActive = TRUE;
                view->pinchStartDistance = distance > 1.0 ? distance : 1.0;
                view->pinchStartMagnification = webkit_web_view_get_magnification(view->webView);
                if (view->pinchStartMagnification <= 0)
                    view->pinchStartMagnification = 1.0;
            }
            return;
        }

        cancel_long_press(view);
        touch_stop_fling(view, TRUE);
        view->touchActive = TRUE;
        view->touchMoved = FALSE;
        view->longPressFired = FALSE;
        view->touchStartX = x;
        view->touchStartY = y;
        view->lastTouchX = x;
        view->lastTouchY = y;
        view->touchLastTime = now;
        view->touchVelocityX = 0;
        view->touchVelocityY = 0;
        view->longPressTimer = g_timeout_add(650, long_press_timeout,
            GUINT_TO_POINTER(view->id));
        return;
    }
    if (kind == 1) {
        int slot = find_touch_slot(view, sequence ? sequence : 1, TRUE);
        if (slot < 0)
            return;
        if (!view->touches[slot].active) {
            view->touches[slot].active = TRUE;
            view->touches[slot].id = sequence ? sequence : 1;
            view->touches[slot].x = x;
            view->touches[slot].y = y;
            view->touches[slot].startX = x;
            view->touches[slot].startY = y;
        }
        view->touches[slot].x = x;
        view->touches[slot].y = y;
        send_dom_touch(view, WPE_EVENT_TOUCH_MOVE, view->touches[slot].id, x, y);

        int count = active_touch_count(view);
        if (count >= 2 || view->pinchActive) {
            cancel_long_press(view);
            if (count >= 2)
                apply_pinch(view);
            view->touchActive = FALSE;
            view->touchMoved = FALSE;
            return;
        }
        if (!view->touchActive)
            return;
        if (!view->touchMoved) {
            if (hypot(x - view->touchStartX, y - view->touchStartY) <= 16.0)
                return;
            if (view->longPressFired)
                return;
            cancel_long_press(view);
            view->touchMoved = TRUE;
            view->lastTouchX = view->touchStartX;
            view->lastTouchY = view->touchStartY;
            view->touchLastTime = now;
        }
        double dx = x - view->lastTouchX;
        double dy = y - view->lastTouchY;
        gint64 dt = now - view->touchLastTime;
        if (dt <= 0)
            dt = 1;
        if (dx != 0 || dy != 0) {
            send_touch_scroll(view, dx, dy, FALSE, x, y);
            double instVX = dx / (double)dt;
            double instVY = dy / (double)dt;
            view->touchVelocityX = view->touchVelocityX * 0.3 + instVX * 0.7;
            view->touchVelocityY = view->touchVelocityY * 0.3 + instVY * 0.7;
        }
        view->lastTouchX = x;
        view->lastTouchY = y;
        view->touchLastTime = now;
        return;
    }
    if (kind == 2) {
        if (sequence == 0)
            sequence = 1;
        int slot = find_touch_slot(view, sequence, FALSE);
        double tx = slot >= 0 ? view->touches[slot].x : x;
        double ty = slot >= 0 ? view->touches[slot].y : y;
        if (slot >= 0) {
            view->touches[slot].x = x;
            view->touches[slot].y = y;
            tx = x;
            ty = y;
        }
        send_dom_touch(view, WPE_EVENT_TOUCH_UP, sequence, x, y);
        remove_touch_slot(view, sequence);

        if (view->pinchActive || active_touch_count(view) > 0) {
            if (active_touch_count(view) < 2)
                view->pinchActive = FALSE;
            if (active_touch_count(view) == 1) {
                /* Remaining finger: stop the pinch and wait for a fresh
                 * drag rather than jumping the page. */
                cancel_long_press(view);
                view->touchActive = FALSE;
                view->touchMoved = FALSE;
            }
            if (active_touch_count(view) == 0) {
                view->pinchActive = FALSE;
                view->touchActive = FALSE;
                view->touchMoved = FALSE;
            }
            return;
        }
        cancel_long_press(view);
        if (!view->touchActive)
            return;
        view->touchActive = FALSE;
        if (view->touchMoved) {
            gint64 idle = now - view->touchLastTime;
            double speed = hypot(view->touchVelocityX, view->touchVelocityY);
            if (idle < 120 && speed > 0.08 && !view->longPressFired) {
                double maxSpeed = 4.0;
                if (speed > maxSpeed) {
                    double k = maxSpeed / speed;
                    view->touchVelocityX *= k;
                    view->touchVelocityY *= k;
                }
                view->touchFlingVX = view->touchVelocityX;
                view->touchFlingVY = view->touchVelocityY;
                view->touchFlingLastTime = now;
                view->lastTouchX = tx;
                view->lastTouchY = ty;
                /* Keep the scroll sequence open (no stop) so the fling
                 * continues the same gesture and phases. */
                view->touchFlingTimer = g_timeout_add(16, touch_fling_tick,
                    GUINT_TO_POINTER(view->id));
            } else
                send_touch_scroll(view, 0, 0, TRUE, tx, ty);
        } else if (!view->longPressFired) {
            /* Synthesize one-finger tap mouse events directly in the UI process. */
            guint32 time = (guint32)(g_get_monotonic_time() / 1000);
            WPEEvent* move = wpe_event_pointer_move_new(WPE_EVENT_POINTER_MOVE,
                view->wpeView, WPE_INPUT_SOURCE_TOUCHSCREEN, time,
                (WPEModifiers)0, tx, ty, 0, 0);
            if (move) {
                wpe_view_event(view->wpeView, move);
                wpe_event_unref(move);
            }
            send_touch_pointer_button(view, TRUE, tx, ty);
            wpe_view_focus_in(view->wpeView);
            send_touch_pointer_button(view, FALSE, tx, ty);
        }
        view->longPressFired = FALSE;
        return;
    }
    /* cancel */
    if (sequence == 0)
        sequence = 1;
    send_dom_touch(view, WPE_EVENT_TOUCH_CANCEL, sequence, x, y);
    remove_touch_slot(view, sequence);
    cancel_long_press(view);
    touch_stop_fling(view, TRUE);
    if (view->touchMoved)
        send_touch_scroll(view, 0, 0, TRUE, x, y);
    view->touchActive = FALSE;
    view->touchMoved = FALSE;
    view->pinchActive = FALSE;
    view->longPressFired = FALSE;
}

static gboolean touch_fling_tick(gpointer userData)
{
    guint viewID = GPOINTER_TO_UINT(userData);
    ServiceView* view = service ? (ServiceView*)g_hash_table_lookup(service->views,
        GUINT_TO_POINTER(viewID)) : NULL;
    if (!view || !view->wpeView) {
        if (view)
            view->touchFlingTimer = 0;
        return G_SOURCE_REMOVE;
    }
    view->touchFlingTimer = 0;
    double vx = view->touchFlingVX;
    double vy = view->touchFlingVY;
    double speed = hypot(vx, vy);
    if (speed <= 0.02) {
        send_touch_scroll(view, 0, 0, TRUE, view->lastTouchX, view->lastTouchY);
        view->touchFlingVX = 0;
        view->touchFlingVY = 0;
        return G_SOURCE_REMOVE;
    }
    gint64 now = g_get_monotonic_time() / 1000;
    double dt = (double)(now - view->touchFlingLastTime);
    if (dt < 1.0)
        dt = 1.0;
    if (dt > 50.0)
        dt = 50.0;
    view->touchFlingLastTime = now;
    const double friction = 0.0036; /* px/ms^2 (stock 3600 px/s^2) */
    double newSpeed = speed - friction * dt;
    if (newSpeed < 0)
        newSpeed = 0;
    double scale = newSpeed / speed;
    double dx = vx * dt;
    double dy = vy * dt;
    view->touchFlingVX = vx * scale;
    view->touchFlingVY = vy * scale;
    send_touch_scroll(view, dx, dy, FALSE, view->lastTouchX, view->lastTouchY);
    if (newSpeed <= 0.02) {
        send_touch_scroll(view, 0, 0, TRUE, view->lastTouchX, view->lastTouchY);
        view->touchFlingVX = 0;
        view->touchFlingVY = 0;
        return G_SOURCE_REMOVE;
    }
    view->touchFlingTimer = g_timeout_add(16, touch_fling_tick,
        GUINT_TO_POINTER(view->id));
    return G_SOURCE_REMOVE;
}

typedef struct {
    guint viewID;
    gboolean down;
    guint keycode;
    guint keyval;
    guint modifiers;
} KeyDispatch;

/* QNX Screen keyboard modifiers (sys/keycodes.h): SHIFT 0x1, CTRL 0x2,
 * ALT 0x4, ALTGR 0x8, CAPS_LOCK 0x10000. */
static WPEModifiers wpe_modifiers_from_screen(int modifiers)
{
    WPEModifiers result = (WPEModifiers)0;
    if (modifiers & 0x1) result = (WPEModifiers)(result | WPE_MODIFIER_KEYBOARD_SHIFT);
    if (modifiers & 0x2) result = (WPEModifiers)(result | WPE_MODIFIER_KEYBOARD_CONTROL);
    if (modifiers & 0x4) result = (WPEModifiers)(result | WPE_MODIFIER_KEYBOARD_ALT);
    if (modifiers & 0x8) result = (WPEModifiers)(result | WPE_MODIFIER_KEYBOARD_ALT);
    if (modifiers & 0x10000) result = (WPEModifiers)(result | WPE_MODIFIER_KEYBOARD_CAPS_LOCK);
    return result;
}

/* Screen KEY_SYM is the Unicode code point for printable keys and
 * KEYCODE_PC_KEYS (0xF000 + PC set-1 offset) for special keys.  WPE expects
 * X11 keysyms: 0xFF00 + the same offset for special keys, Latin-1 1:1 for
 * printable characters, and 0x01000000 | codepoint for other Unicode. */
static guint screen_keyval_to_wpe(guint keyval)
{
    if ((keyval & 0xFF00) == 0xF000)
        return 0xFF00 | (keyval & 0xFF);
    switch (keyval) {
    case 0x08:
        return 0xFF08; /* BackSpace */
    case 0x09:
        return 0xFF09; /* Tab */
    case 0x0D:
        return 0xFF0D; /* Return */
    case 0x1B:
        return 0xFF1B; /* Escape */
    case 0x7F:
        return 0xFFFF; /* Delete */
    default:
        break;
    }
    if (keyval >= 0x20 && keyval <= 0x7E)
        return keyval;
    if (keyval >= 0xA0 && keyval <= 0xFF)
        return keyval;
    if (keyval > 0xFF && keyval <= 0x10FFFF)
        return 0x01000000 | keyval;
    return keyval;
}

static gboolean is_printable_keyval(guint keyval)
{
    if (keyval >= 0x20 && keyval <= 0x7E)
        return TRUE;
    if (keyval >= 0xA0 && keyval <= 0xFF)
        return TRUE;
    if ((keyval & 0xFF000000) == 0x01000000)
        return TRUE;
    return FALSE;
}

static gboolean dispatch_key_cb(gpointer userData)
{
    KeyDispatch* key = (KeyDispatch*)userData;
    ServiceView* view = (ServiceView*)g_hash_table_lookup(service->views, GUINT_TO_POINTER(key->viewID));
    if (view && view->wpeView && view->inputFocused) {
        static int logged = 0;
        if (logged < 12) {
            ++logged;
            g_printerr("bb10-engine: key view=%u down=%d code=%u val=0x%x mods=0x%x\n",
                view->id, key->down, key->keycode, key->keyval, key->modifiers);
        }
        /* BB10 SYM key (QNX keysym 0xF0D3): open the symbol picker. */
        if (key->keyval == 0xF0D3) {
            if (key->down)
                send_vkb_command(2, view->id);
            g_free(key);
            return G_SOURCE_REMOVE;
        }
        guint keyval = screen_keyval_to_wpe(key->keyval);
        WPEModifiers modifiers = wpe_modifiers_from_screen((int)key->modifiers);
        /* BB10 physical keyboards produce alternate characters with Alt
         * (e.g. Alt+P = '@').  WebKit's editor drops text insertion when
         * altKey() is set, so treat Alt/AltGr as a character selector for
         * printable keysyms that are not combined with Ctrl. */
        if ((modifiers & WPE_MODIFIER_KEYBOARD_ALT) && !(modifiers & WPE_MODIFIER_KEYBOARD_CONTROL)
            && is_printable_keyval(keyval))
            modifiers = (WPEModifiers)(modifiers & ~WPE_MODIFIER_KEYBOARD_ALT);
        wpe_view_focus_in(view->wpeView);
        WPEInputSource source = WPE_INPUT_SOURCE_KEYBOARD;
        WPEEvent* event = wpe_event_keyboard_new(
            key->down ? WPE_EVENT_KEYBOARD_KEY_DOWN : WPE_EVENT_KEYBOARD_KEY_UP,
            view->wpeView, source, (guint32)(g_get_monotonic_time() / 1000),
            modifiers, key->keycode, keyval);
        if (event) {
            wpe_view_event(view->wpeView, event);
            wpe_event_unref(event);
        }
    }
    g_free(key);
    return G_SOURCE_REMOVE;
}

static void dispatch_key(guint viewID, gboolean down, guint keycode, guint keyval,
    guint modifiers)
{
    KeyDispatch* key = g_new0(KeyDispatch, 1);
    key->viewID = viewID;
    key->down = down;
    key->keycode = keycode;
    key->keyval = keyval;
    key->modifiers = modifiers;
    g_main_context_invoke(NULL, dispatch_key_cb, key);
}

typedef struct {
    gpointer window;
    int kind;
    guint32 sequence;
    double x;
    double y;
    gboolean pretouch;
} ScreenTouchEvent;

static gboolean dispatch_screen_touch(gpointer userData)
{
    ScreenTouchEvent* input = (ScreenTouchEvent*)userData;
    if (input->pretouch) {
        g_free(input);
        return G_SOURCE_REMOVE;
    }
    static int logged = 0;
    if (logged < 12) {
        ++logged;
        g_printerr("bb10-engine: screen touch window=%p kind=%d seq=%u x=%.0f y=%.0f\n",
            input->window, input->kind, input->sequence, input->x, input->y);
    }
    GHashTableIter iter;
    gpointer key, value;
    g_hash_table_iter_init(&iter, service->views);
    while (g_hash_table_iter_next(&iter, &key, &value)) {
        ServiceView* view = (ServiceView*)value;
        if (!view->wpeView)
            continue;
        WPEToplevel* toplevel = wpe_view_get_toplevel(view->wpeView);
        if (!toplevel || !WPE_IS_TOPLEVEL_BB10(toplevel))
            continue;
        if (wpe_toplevel_bb10_get_window(toplevel) == input->window) {
            dispatch_touch(view, input->kind, input->sequence, input->x, input->y);
            break;
        }
    }
    g_free(input);
    return G_SOURCE_REMOVE;
}

static gpointer view_input_thread(gpointer userData)
{
    ViewInputContext* input = (ViewInputContext*)userData;
    screen_context_t context = input->context;
    guint viewID = input->viewID;

    /* The touch session must belong to the context that owns the page
     * window.  A session on the service display does not receive input for a
     * page window created on a per-view display.  The stock platform does
     * exactly this in BlackBerryPlatformScreenPrivate::createTouchInputSession
     * (screen_create_session_type(MTOUCH_TOUCH), ZORDER=-1, flush). */
    screen_session_t session = NULL;
    if (screen_create_session_type(&session, context, SCREEN_EVENT_MTOUCH_TOUCH) == 0) {
        int zorder = -1;
        screen_set_session_property_iv(session, SCREEN_PROPERTY_ZORDER, &zorder);
        screen_flush_context(context, 0);
        g_printerr("bb10-engine: view %u touch input session created\n", viewID);
    } else
        g_printerr("bb10-engine: view %u screen_create_session_type failed: %s\n",
            viewID, g_strerror(errno));

    screen_event_t event = NULL;
    if (screen_create_event(&event) != 0) {
        g_printerr("bb10-engine: view %u screen_create_event failed: %s\n",
            viewID, g_strerror(errno));
        if (session)
            screen_destroy_session(session);
        g_free(input);
        return NULL;
    }
    g_printerr("bb10-engine: view %u screen input thread started\n", viewID);

    /* The stock platform reads Screen input with screen_get_event() rather
     * than BPS; use the same path and a 100 ms timeout so the thread can exit
     * after the view is destroyed. */
    while (!g_atomic_int_get(&input->stop)) {
        int rc = screen_get_event(context, event, 100000000ULL);
        if (rc != 0) {
            if (errno == ETIMEDOUT || errno == EAGAIN || errno == EINTR)
                continue;
            g_printerr("bb10-engine: view %u screen_get_event failed: %s\n",
                viewID, g_strerror(errno));
            break;
        }

        int type = 0;
        if (screen_get_event_property_iv(event, SCREEN_PROPERTY_TYPE, &type) != 0)
            continue;
        if (type == SCREEN_EVENT_NONE) {
            /* A timeout returns EVENT_NONE.  If the driver ever returns it
             * immediately, do not spin at 100% CPU on a low-priority thread. */
            usleep(20000);
            continue;
        }
        if (type == SCREEN_EVENT_POINTER) {
            int position[2] = { 0, 0 }, buttons = 0, mods = 0;
            screen_get_event_property_iv(event, SCREEN_PROPERTY_POSITION, position);
            screen_get_event_property_iv(event, SCREEN_PROPERTY_BUTTONS, &buttons);
            screen_get_event_property_iv(event, SCREEN_PROPERTY_MODIFIERS, &mods);
            PointerDispatch* pointer = g_new0(PointerDispatch, 1);
            pointer->viewID = viewID;
            pointer->x = position[0];
            pointer->y = position[1];
            pointer->buttons = buttons;
            pointer->modifiers = mods;
            g_main_context_invoke(NULL, dispatch_pointer_cb, pointer);
            continue;
        }
        if (type == SCREEN_EVENT_KEYBOARD) {
            int flags = 0, sym = 0, cap = 0, scan = 0, mods = 0;
            screen_get_event_property_iv(event, SCREEN_PROPERTY_KEY_FLAGS, &flags);
            screen_get_event_property_iv(event, SCREEN_PROPERTY_KEY_SYM, &sym);
            screen_get_event_property_iv(event, SCREEN_PROPERTY_KEY_CAP, &cap);
            screen_get_event_property_iv(event, SCREEN_PROPERTY_KEY_SCAN, &scan);
            screen_get_event_property_iv(event, SCREEN_PROPERTY_KEY_MODIFIERS, &mods);
            dispatch_key(viewID, (flags & SCREEN_FLAG_KEY_DOWN) != 0,
                (guint)scan, (guint)(sym ? sym : cap), (guint)mods);
            continue;
        }
        if (type != SCREEN_EVENT_MTOUCH_TOUCH && type != SCREEN_EVENT_MTOUCH_MOVE
            && type != SCREEN_EVENT_MTOUCH_RELEASE
            && type != SCREEN_EVENT_MTOUCH_PRETOUCH)
            continue;

        gpointer window = NULL;
        int position[2] = { 0, 0 };
        int touch = 0;
        screen_get_event_property_pv(event, SCREEN_PROPERTY_WINDOW, &window);
        screen_get_event_property_iv(event, SCREEN_PROPERTY_POSITION, position);
        if (screen_get_event_property_iv(event, SCREEN_PROPERTY_TOUCH_ID, &touch) != 0)
            screen_get_event_property_iv(event, SCREEN_PROPERTY_SEQUENCE_ID, &touch);

        ScreenTouchEvent* dispatched = g_new0(ScreenTouchEvent, 1);
        dispatched->window = window;
        dispatched->kind = type == SCREEN_EVENT_MTOUCH_TOUCH ? 0
            : (type == SCREEN_EVENT_MTOUCH_MOVE ? 1 : 2);
        dispatched->sequence = (guint32)touch;
        dispatched->x = position[0];
        dispatched->y = position[1];
        dispatched->pretouch = type == SCREEN_EVENT_MTOUCH_PRETOUCH;
        g_main_context_invoke(NULL, dispatch_screen_touch, dispatched);
    }

    screen_destroy_event(event);
    if (session)
        screen_destroy_session(session);
    g_printerr("bb10-engine: view %u screen input thread stopped\n", viewID);
    g_free(input);
    return NULL;
}

static void log_context_windows(screen_context_t context, guint viewID)
{
    int count = 0;
    if (screen_get_context_property_iv(context, SCREEN_PROPERTY_WINDOW_COUNT, &count) != 0) {
        g_printerr("bb10-engine: view %u context windows count failed: %s\n", viewID, g_strerror(errno));
        return;
    }
    g_printerr("bb10-engine: view %u context windows count=%d\n", viewID, count);
    if (count <= 0)
        return;
    screen_window_t* wins = g_new0(screen_window_t, count);
    if (screen_get_context_property_pv(context, SCREEN_PROPERTY_WINDOWS, (void**)wins) == 0) {
        for (int i = 0; i < count; ++i) {
            int pos[2] = { 0, 0 }, sz[2] = { 0, 0 }, vis = -1, z = 0, sens = -1, owner = -1;
            char grp[128] = "", id[128] = "", cls[128] = "";
            screen_get_window_property_iv(wins[i], SCREEN_PROPERTY_POSITION, pos);
            screen_get_window_property_iv(wins[i], SCREEN_PROPERTY_SIZE, sz);
            screen_get_window_property_iv(wins[i], SCREEN_PROPERTY_VISIBLE, &vis);
            screen_get_window_property_iv(wins[i], SCREEN_PROPERTY_ZORDER, &z);
            screen_get_window_property_iv(wins[i], SCREEN_PROPERTY_SENSITIVITY, &sens);
            screen_get_window_property_iv(wins[i], SCREEN_PROPERTY_OWNER_PID, &owner);
            screen_get_window_property_cv(wins[i], SCREEN_PROPERTY_GROUP, sizeof grp - 1, grp);
            screen_get_window_property_cv(wins[i], SCREEN_PROPERTY_ID_STRING, sizeof id - 1, id);
            screen_get_window_property_cv(wins[i], SCREEN_PROPERTY_CLASS, sizeof cls - 1, cls);
            g_printerr("bb10-engine: view %u win[%d] pos=%d,%d size=%dx%d vis=%d z=%d sens=%d owner=%d grp='%s' id='%s' cls='%s'\n",
                viewID, i, pos[0], pos[1], sz[0], sz[1], vis, z, sens, owner, grp, id, cls);
        }
    }
    g_free(wins);
}

static void start_view_input(ServiceView* view)
{
    if (!view || !view->display)
        return;
    screen_context_t context = (screen_context_t)wpe_display_bb10_get_context(view->display);
    if (!context)
        return;
    log_context_windows(context, view->id);
    ViewInputContext* input = g_new0(ViewInputContext, 1);
    input->context = context;
    input->viewID = view->id;
    g_hash_table_insert(viewInputs, GUINT_TO_POINTER(view->id), input);
    g_thread_new("bb10-view-input", view_input_thread, input);
}

static ServiceView* input_target_view()
{
    ServiceView* fallback = NULL;
    GHashTableIter iter;
    gpointer key, value;
    g_hash_table_iter_init(&iter, service->views);
    while (g_hash_table_iter_next(&iter, &key, &value)) {
        ServiceView* view = (ServiceView*)value;
        if (!view->visible)
            continue;
        if (view->focused)
            return view;
        if (!fallback)
            fallback = view;
    }
    return fallback;
}

static ServiceView* view_at_point(double x, double y, int* localX, int* localY)
{
    ServiceView* best = NULL;
    int bestZ = -G_MAXINT;
    GHashTableIter iter;
    gpointer key, value;
    g_hash_table_iter_init(&iter, service->views);
    while (g_hash_table_iter_next(&iter, &key, &value)) {
        ServiceView* view = (ServiceView*)value;
        if (!view->wpeView || !view->visible)
            continue;
        WPEToplevel* toplevel = wpe_view_get_toplevel(view->wpeView);
        if (!toplevel || !WPE_IS_TOPLEVEL_BB10(toplevel))
            continue;
        screen_window_t window = (screen_window_t)wpe_toplevel_bb10_get_window(toplevel);
        int position[2] = { view->x, view->y };
        int size[2] = { view->width, view->height };
        int zorder = wpe_toplevel_bb10_get_zorder(toplevel);
        if (window) {
            screen_get_window_property_iv(window, SCREEN_PROPERTY_POSITION, position);
            screen_get_window_property_iv(window, SCREEN_PROPERTY_SIZE, size);
            screen_get_window_property_iv(window, SCREEN_PROPERTY_ZORDER, &zorder);
        }
        if (x < position[0] || y < position[1]
            || x >= position[0] + size[0] || y >= position[1] + size[1])
            continue;
        if (zorder > bestZ) {
            bestZ = zorder;
            best = view;
            if (localX) *localX = (int)(x - position[0]);
            if (localY) *localY = (int)(y - position[1]);
        }
    }
    return best;
}

static gboolean udp_input_cb(gint fd, GIOCondition condition, gpointer)
{
    UNUSED_PARAM(condition);
    char buffer[128];
    for (;;) {
        struct sockaddr_in from;
        socklen_t fromLength = sizeof from;
        ssize_t length = recvfrom(fd, buffer, sizeof buffer - 1, 0,
            (struct sockaddr*)&from, &fromLength);
        if (length <= 0)
            break;
        buffer[length] = 0;
    if (buffer[0] == 'P') {
        int buttons = 0, modifiers = 0;
        double x = 0, y = 0;
        if (sscanf(buffer, "P %d %lf %lf %d", &buttons, &x, &y, &modifiers) == 4) {
            ServiceView* view = input_target_view();
            if (view && view->visible && view_local_point(view, &x, &y))
                dispatch_pointer(view, x, y, buttons, modifiers);
        }
        continue;
    }

    if (buffer[0] == 'K') {
        int down = 0, keycode = 0, keyval = 0, modifiers = 0;
        if (sscanf(buffer, "K %d %d %d %d", &down, &keycode, &keyval, &modifiers) == 4) {
            ServiceView* view = input_target_view();
            if (view && view->inputFocused)
                dispatch_key(view->id, down != 0, (guint)keycode, (guint)keyval,
                    (guint)modifiers);
        }
        continue;
    }

    int kind = 0;
    unsigned touch = 0;
    double x = 0, y = 0;
    if (sscanf(buffer, "T %d %u %lf %lf", &kind, &touch, &x, &y) != 4)
        continue;

    /* The host forwards display coordinates.  Pick the topmost engine window
     * under the point: the page covers the content area, the UI covers the
     * action bar (and the whole screen when overlays are open). */
    int localX = 0, localY = 0;
    ServiceView* view = view_at_point(x, y, &localX, &localY);
    if (!view || !view->wpeView || !view->visible)
        continue;
    x = localX;
    y = localY;
    if (kind == 0)
        set_view_active(view, TRUE);

    dispatch_touch(view, kind, touch, x, y);
    }
    return G_SOURCE_CONTINUE;
}

static void websocket_message(SoupWebsocketConnection* connection, SoupWebsocketDataType type,
    GBytes* message, gpointer)
{    UNUSED_PARAM(connection);
    if (type != SOUP_WEBSOCKET_DATA_TEXT)
        return;
    gsize size = 0;
    const char* text = (const char*)g_bytes_get_data(message, &size);
    if (!text || !size)
        return;
    g_autofree char* line = g_strndup(text, size);
    /* Compact touch packet: "T <view> <sequence> <kind> <x> <y>". */
    if (line[0] != 'T')
        return;
    unsigned viewId = 0, sequence = 0;
    int kind = 0;
    double x = 0, y = 0;
    if (sscanf(line, "T %u %u %d %lf %lf", &viewId, &sequence, &kind, &x, &y) != 5)
        return;
    char idString[16];
    snprintf(idString, sizeof idString, "%u", viewId);
    dispatch_touch(view_for_id(idString), kind, sequence, x, y);
}

static void websocket_handler(SoupServer* server, SoupServerMessage* msg, const char* path,
    SoupWebsocketConnection* connection, gpointer)
{
    UNUSED_PARAM(server);
    UNUSED_PARAM(path);

    GUri* uri = soup_server_message_get_uri(msg);
    const char* token = token_from_query(uri ? g_uri_get_query(uri) : NULL);
    if (!token_is_valid(token)) {
        soup_websocket_connection_close(connection, SOUP_WEBSOCKET_CLOSE_POLICY_VIOLATION, "forbidden");
        return;
    }

    service->clients = g_list_prepend(service->clients, g_object_ref(connection));
    g_signal_connect(connection, "closed", G_CALLBACK(websocket_closed), NULL);
    g_signal_connect(connection, "message", G_CALLBACK(websocket_message), NULL);
    soup_websocket_connection_send_text(connection, "{\"event\":\"ready\",\"id\":0,\"value\":null}");
}

static gboolean parent_tick(gpointer userData)
{
    UNUSED_PARAM(userData);
    if (expectedParent > 0 && getppid() != expectedParent) {
        g_printerr("bb10-engine: parent %d exited; shutting down\n", (int)expectedParent);
        if (loop)
            g_main_loop_quit(loop);
        return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}

static gboolean quit_on_signal(gpointer)
{
    if (loop)
        g_main_loop_quit(loop);
    return G_SOURCE_REMOVE;
}

/* ---------------------------------------------------------------------
 * Native UI bridge
 *
 * The UI view runs inside this process, so the UI talks to the engine
 * through a script message handler instead of loopback HTTP (which the
 * BB10 WebProcess cannot reach reliably).  The JS side sends one
 * \x1f-separated packet: method, id, arg1..arg4.  The reply is a string.
 * ------------------------------------------------------------------- */

static void apply_view_geometry(ServiceView* view, int x, int y, int width, int height)
{
    view->x = x;
    view->y = y;
    view->width = width;
    view->height = height;
    if (view->wpeView) {
        if (WPEToplevel* toplevel = wpe_view_get_toplevel(view->wpeView)) {
            wpe_toplevel_bb10_set_position(toplevel, x, y);
            wpe_toplevel_resize(toplevel, width, height);
            wpe_toplevel_bb10_set_visible(toplevel, view->visible && !app_suspended());
        }
    }
    GString* value = g_string_new(NULL);
    g_string_append_printf(value, "{\"x\":%d,\"y\":%d,\"width\":%d,\"height\":%d}",
        x, y, width, height);
    emit_property_event(view, "Viewport", value->str);
    g_string_free(value, TRUE);
}

static void set_view_active(ServiceView* view, gboolean active)
{
    if (!view)
        return;
    if (active) {
        GHashTableIter iter;
        gpointer key, other;
        g_hash_table_iter_init(&iter, service->views);
        while (g_hash_table_iter_next(&iter, &key, &other)) {
            if (other != view)
                ((ServiceView*)other)->focused = FALSE;
        }
    }
    view->focused = active;
    if (view->wpeView) {
        if (active)
            wpe_view_focus_in(view->wpeView);
        else
            wpe_view_focus_out(view->wpeView);
    }
}

static char* host_ui_dispatch(ServiceView* uiView, const char* method,
    const char* idString, const char* a1, const char* a2, const char* a3, const char* a4)
{
    if (!method)
        return g_strdup("ERR no method");

    if (!strcmp(method, "reset")) {
        GList* ids = NULL;
        GHashTableIter iter;
        gpointer key, value;
        g_hash_table_iter_init(&iter, service->views);
        while (g_hash_table_iter_next(&iter, &key, &value)) {
            if (value != uiView)
                ids = g_list_prepend(ids, key);
        }
        for (GList* item = ids; item; item = item->next)
            view_destroy((ServiceView*)g_hash_table_lookup(service->views, item->data));
        g_list_free(ids);
        return g_strdup("0");
    }

    if (!strcmp(method, "create")) {
        long freeMemory = available_memory_kb();
        if (freeMemory >= 0 && freeMemory < 128 * 1024)
            return g_strdup("ERR low memory");
        ServiceView* view = create_view(uiView ? uiView->groupName : NULL);
        return g_strdup_printf("%u", view->id);
    }

    if (!strcmp(method, "back")) {
        ServiceView* target = view_for_back();
        if (target)
            webkit_web_view_go_back(target->webView);
        return g_strdup(target ? "OK" : "ERR no back");
    }

    ServiceView* view = view_for_id(idString);

    if (!strcmp(method, "destroy") || !strcmp(method, "delete")
        || !strcmp(method, "destroyIfNotRejectedByUser")) {
        if (view && view != uiView)
            view_destroy(view);
        return g_strdup("OK");
    }
    if (!view)
        return g_strdup("ERR no view");

    if (!strcmp(method, "setGeometry")) {
        apply_view_geometry(view, a1 ? atoi(a1) : 0, a2 ? atoi(a2) : 0,
            a3 ? atoi(a3) : view->width, a4 ? atoi(a4) : view->height);
        return g_strdup("OK");
    }
    if (!strcmp(method, "setVisible")) {
        view->visible = arg_bool(a1, TRUE);
        if (view->wpeView) {
            if (WPEToplevel* toplevel = wpe_view_get_toplevel(view->wpeView))
                wpe_toplevel_bb10_set_visible(toplevel, view->visible && !app_suspended());
            wpe_view_set_visible(view->wpeView, !app_suspended());
        }
        emit_property_event(view, "Visible", view->visible ? "true" : "false");
        return g_strdup("OK");
    }
    if (!strcmp(method, "setZOrder")) {
        if (view->wpeView) {
            if (WPEToplevel* toplevel = wpe_view_get_toplevel(view->wpeView))
                wpe_toplevel_bb10_set_zorder(toplevel, a1 ? atoi(a1) : 0);
        }
        return g_strdup("OK");
    }
    if (!strcmp(method, "setActive") || !strcmp(method, "setFocus") || !strcmp(method, "assignFocus")) {
        set_view_active(view, arg_bool(a1, TRUE));
        return g_strdup("OK");
    }
    if (!strcmp(method, "loadURL") || !strcmp(method, "load") || !strcmp(method, "loadUrl")) {
        if (a1 && *a1)
            queue_load(view, a1);
        return g_strdup("OK");
    }
    if (!strcmp(method, "reload")) {
        const char* uri = webkit_web_view_get_uri(view->webView);
        if (uri && *uri)
            queue_load(view, uri);
        return g_strdup("OK");
    }
    if (!strcmp(method, "stop")) {
        webkit_web_view_stop_loading(view->webView);
        return g_strdup("OK");
    }
    if (!strcmp(method, "goBack")) {
        if (webkit_web_view_can_go_back(view->webView))
            webkit_web_view_go_back(view->webView);
        return g_strdup("OK");
    }
    if (!strcmp(method, "goForward")) {
        if (webkit_web_view_can_go_forward(view->webView))
            webkit_web_view_go_forward(view->webView);
        return g_strdup("OK");
    }
    if (!strcmp(method, "getTitle"))
        return g_strdup(webkit_web_view_get_title(view->webView) ? webkit_web_view_get_title(view->webView) : "");
    if (!strcmp(method, "getUrl") || !strcmp(method, "location")) {
        const char* uri = webkit_web_view_get_uri(view->webView);
        return g_strdup(uri ? uri : "");
    }
    if (!strcmp(method, "canGoBack"))
        return g_strdup(webkit_web_view_can_go_back(view->webView) ? "true" : "false");
    if (!strcmp(method, "canGoForward"))
        return g_strdup(webkit_web_view_can_go_forward(view->webView) ? "true" : "false");
    if (!strcmp(method, "takePopupURL")) {
        char* url = service->pendingPopupURL;
        service->pendingPopupURL = NULL;
        return url ? url : g_strdup("");
    }
    if (!strcmp(method, "findString")) {
        WebKitFindController* find = webkit_web_view_get_find_controller(view->webView);
        if (a1 && *a1) {
            g_free(view->findText);
            view->findText = g_strdup(a1);
            view->findIndex = 1;
            webkit_find_controller_search(find, a1,
                WEBKIT_FIND_OPTIONS_CASE_INSENSITIVE | WEBKIT_FIND_OPTIONS_WRAP_AROUND, G_MAXUINT);
        } else {
            webkit_find_controller_search_finish(find);
        }
        return g_strdup("0");
    }
    if (!strcmp(method, "setBackgroundColor")) {
        if (a1) {
            char color[16];
            snprintf(color, sizeof color, "#%06x", (unsigned)(g_ascii_strtoull(a1, NULL, 10) & 0xFFFFFF));
            WebKitColor webkitColor;
            if (webkit_color_parse(&webkitColor, color))
                webkit_web_view_set_background_color(view->webView, &webkitColor);
        }
        return g_strdup("OK");
    }
    if (!strcmp(method, "dialogResponse")) {
        if (pendingDialog && a1
            && (guint)g_ascii_strtoull(a1, NULL, 10) == pendingDialog->handle) {
            PendingDialog* pending = pendingDialog;
            pendingDialog = NULL;
            char* decoded = (a2 && *a2) ? g_uri_unescape_string(a2, NULL) : NULL;
            close_pending_dialog(pending, arg_bool(a3, FALSE), decoded ? decoded : "");
            g_free(decoded);
        }
        return g_strdup("OK");
    }
    if (!strcmp(method, "handleContextMenuResponse")) {
        if (!a1)
            return g_strdup("ERR bad args");
        if (!strcmp(a1, "OpenLink") && view->contextLinkURI)
            queue_load(view, view->contextLinkURI);
        else if (!strcmp(a1, "ViewImage") && view->contextImageURI)
            queue_load(view, view->contextImageURI);
        else if (!strcmp(a1, "Copy"))
            webkit_web_view_execute_editing_command(view->webView, "Copy");
        else if (!strcmp(a1, "Cut"))
            webkit_web_view_execute_editing_command(view->webView, "Cut");
        else if (!strcmp(a1, "Paste"))
            webkit_web_view_execute_editing_command(view->webView, "Paste");
        else if (!strcmp(a1, "SelectAll") || !strcmp(a1, "Select"))
            webkit_web_view_execute_editing_command(view->webView, "SelectAll");
        return g_strdup("OK");
    }
    if (!strncmp(method, "download.", 9)) {
        unsigned downloadID = idString ? (unsigned)g_ascii_strtoull(idString, NULL, 10) : 0;
        Download* item = (Download*)g_hash_table_lookup(downloads, GUINT_TO_POINTER(downloadID));
        if (!item)
            return g_strdup("ERR no download");
        if (!strcmp(method, "download.updateDownload") && a1) {
            if (!strcmp(a1, "ActionDiscard")) {
                webkit_download_cancel(item->download);
                if (item->tempPath)
                    g_remove(item->tempPath);
                item->done = TRUE;
            } else if (!strcmp(a1, "ActionSave") && a2 && *a2) {
                g_free(item->finalPath);
                item->finalPath = g_strdup(a2);
                webkit_download_set_destination(item->download, item->finalPath);
            }
        }
        return g_strdup("OK");
    }
    if (!strcmp(method, "downloadUrl")) {
        if (a1 && *a1)
            webkit_web_view_download_uri(view->webView, a1);
        return g_strdup("OK");
    }
    if (!strcmp(method, "executeJavaScript")) {
        if (a1) {
            JavaScriptRequest* request = g_new0(JavaScriptRequest, 1);
            request->view = view;
            request->resultID = ++service->nextJSResultID;
            webkit_web_view_evaluate_javascript(view->webView, a1, -1, NULL, NULL, NULL,
                javascript_finished, request);
            return g_strdup_printf("%u", request->resultID);
        }
        return g_strdup("ERR bad args");
    }
    if (!strcmp(method, "log"))
        return g_strdup("OK");
    if (!strncmp(method, "set", 3) || !strncmp(method, "enable", 6)
        || !strncmp(method, "notify", 6) || !strcmp(method, "cancelSelection")
        || !strcmp(method, "cancelContextMenu") || !strcmp(method, "createTouchInputSession")
        || !strcmp(method, "destroyTouchInputSession") || !strcmp(method, "applicationBackButtonEvent")
        || !strcmp(method, "openWindowResponse"))
        return g_strdup("OK");
    return g_strdup("OK");
}

static void on_host_ui_message(WebKitUserContentManager* manager, JSCValue* value,
    WebKitScriptMessageReply* reply, gpointer userData)
{
    UNUSED_PARAM(manager);
    ServiceView* uiView = (ServiceView*)userData;
    char* text = (value && jsc_value_is_string(value)) ? jsc_value_to_string(value) : NULL;
    g_printerr("bb10-engine: ui message %s\n", text ? text : "(not a string)");
    char* result = NULL;
    if (text) {
        gchar** parts = g_strsplit(text, "\x1f", 8);
        result = host_ui_dispatch(uiView, parts[0], parts[1],
            parts[2], parts[3], parts[4], parts[5]);
        g_strfreev(parts);
    }
    if (!result)
        result = g_strdup("ERR bad message");
    JSCContext* context = value ? jsc_value_get_context(value) : NULL;
    if (context) {
        JSCValue* replyValue = jsc_value_new_string(context, result);
        webkit_script_message_reply_return_value(reply, replyValue);
        g_object_unref(replyValue);
    } else {
        webkit_script_message_reply_return_error_message(reply, "no context");
    }
    g_printerr("bb10-engine: ui reply %s\n", result);
    g_free(result);
    g_free(text);
}

static void create_host_ui_view(void)
{
    const char* url = g_getenv("LUMINA_UI_URL");
    const char* uiFile = g_getenv("LUMINA_UI_FILE");
    if ((!url || !*url) && (!uiFile || !*uiFile))
        return;

    const char* group = g_getenv("LUMINA_WINDOW_GROUP");
    const char* windowId = g_getenv("LUMINA_WINDOW_ID");
    ServiceView* view = create_view_with_id(group ? group : "", windowId);
    hostUIView = view;

    WebKitUserContentManager* manager = webkit_web_view_get_user_content_manager(view->webView);
    if (manager) {
        webkit_user_content_manager_register_script_message_handler_with_reply(manager, "lumina", NULL);
        g_signal_connect(manager, "script-message-with-reply-received::lumina",
            G_CALLBACK(on_host_ui_message), view);
    }
    view->x = 0;
    view->y = 0;
    view->width = 720;
    view->height = 720;
    if (const char* size = g_getenv("LUMINA_SCREEN_SIZE")) {
        int width = 0, height = 0;
        if (sscanf(size, "%dx%d", &width, &height) == 2 && width > 0 && height > 0) {
            view->width = width;
            view->height = height;
        }
    }
    int zorder = 1;
    if (const char* z = g_getenv("LUMINA_UI_ZORDER"))
        zorder = atoi(z);
    view->visible = TRUE;

    if (view->wpeView) {
        if (WPEToplevel* toplevel = wpe_view_get_toplevel(view->wpeView)) {
            wpe_toplevel_bb10_set_position(toplevel, 0, 0);
            wpe_toplevel_resize(toplevel, view->width, view->height);
            wpe_toplevel_bb10_set_zorder(toplevel, zorder);
            wpe_toplevel_bb10_set_visible(toplevel, !app_suspended());
        }
        wpe_view_set_visible(view->wpeView, !app_suspended());
    }

    GString* geometry = g_string_new(NULL);
    g_string_append_printf(geometry,
        "{\"x\":%d,\"y\":%d,\"width\":%d,\"height\":%d}",
        view->x, view->y, view->width, view->height);
    emit_property_event(view, "Viewport", geometry->str);
    g_string_free(geometry, TRUE);

    /* The UI reads its own engine address and view id from the URL. */
    const char* token = service->token ? service->token : "";
    guint port = 0;
    if (const char* portString = g_getenv("BB10_ENGINE_PORT"))
        port = (guint)g_ascii_strtoull(portString, NULL, 10);
    if (!port)
        port = 8765;
    GString* fullUrl = g_string_new(url ? url : "");
    g_string_append_printf(fullUrl, "%cengine=127.0.0.1:%u:%s&view=%u",
        (url && strchr(url, '?')) ? '&' : '?', port, token, view->id);

    g_printerr("bb10-engine: host UI view %u %dx%d z=%d file=%s\n",
        view->id, view->width, view->height, zorder, uiFile ? uiFile : "-");

    /* file:// loads are shown as plain text when the port has no MIME
     * database.  Load the packaged HTML with its real content type and a
     * file base URI so relative css/js still resolve. */
    if (uiFile && *uiFile) {
        gchar* html = NULL;
        gsize length = 0;
        if (g_file_get_contents(uiFile, &html, &length, NULL)) {
            GString* base = g_string_new("file://");
            g_string_append(base, uiFile);
            char* quotedGroup = g_uri_escape_string(group, NULL, TRUE);
            g_string_append_printf(base, "%cengine=127.0.0.1:%u:%s&view=%u&group=%s",
                strchr(uiFile, '?') ? '&' : '?', port, token, view->id,
                quotedGroup ? quotedGroup : "");
            g_free(quotedGroup);
            webkit_web_view_load_html(view->webView, html, base->str);
            g_printerr("bb10-engine: host UI html %" G_GSIZE_FORMAT " bytes base=%s\n",
                length, base->str);
            g_string_free(base, TRUE);
            g_free(html);
            g_string_free(fullUrl, TRUE);
            return;
        }
    }

    queue_load(view, fullUrl->str);
    g_string_free(fullUrl, TRUE);
}

extern "C" int main(int argc, char** argv)
{
    UNUSED_PARAM(argc);
    UNUSED_PARAM(argv);
    g_printerr("bb10-engine: main\n");

    /* Single-process only: one shared WebProcess for all views.  WebKit reads
     * this when it creates the web context, so force it before any view. */
    g_setenv("BB10_WEBKIT_SINGLE_PROCESS", "1", TRUE);
    g_unsetenv("BB10_WEBKIT_MULTI_PROCESS");

    if (bps_initialize() != BPS_SUCCESS)
        g_printerr("bb10-engine: bps_initialize failed\n");

    if (const char* parent = g_getenv("BB10_ENGINE_PARENT_PID"))
        expectedParent = (pid_t)g_ascii_strtoll(parent, NULL, 10);

    service = g_new0(Service, 1);
    service->views = g_hash_table_new(g_direct_hash, g_direct_equal);
    downloads = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, free_download);
    navigationQueue = g_queue_new();
    viewInputs = g_hash_table_new(g_direct_hash, g_direct_equal);
    const char* autoRestart = g_getenv("BB10_ENGINE_AUTO_RESTART");
    autoRestartWebProcess = autoRestart && *autoRestart && strcmp(autoRestart, "0") != 0;
    WebKitNetworkSession* networkSession = webkit_network_session_get_default();
    g_signal_connect(networkSession, "download-started",
        G_CALLBACK(on_download_started), NULL);
    if (const char* cookieStorage = g_getenv("BB10_WPE_COOKIE_STORAGE"); cookieStorage && *cookieStorage) {
        WebKitCookieManager* cookieManager = webkit_network_session_get_cookie_manager(networkSession);
        webkit_cookie_manager_set_persistent_storage(cookieManager, cookieStorage, WEBKIT_COOKIE_PERSISTENT_STORAGE_SQLITE);
        g_printerr("bb10-engine: cookie persistent storage %s\n", cookieStorage);
    }

    /* BB10 has 2 GB of RAM shared by the whole system.  React to pressure
     * early (drop caches, GC) instead of letting the kernel reclaim pages
     * from eMMC, which is where this device has faulted before. */
    WebKitMemoryPressureSettings* pressure = webkit_memory_pressure_settings_new();
    webkit_memory_pressure_settings_set_memory_limit(pressure, 512);
    webkit_memory_pressure_settings_set_conservative_threshold(pressure, 0.45);
    webkit_memory_pressure_settings_set_strict_threshold(pressure, 0.6);
    webkit_memory_pressure_settings_set_poll_interval(pressure, 5);
    webkit_network_session_set_memory_pressure_settings(pressure);
    webkit_memory_pressure_settings_free(pressure);
    service->warnedMethods = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);

    guint port = 0;
    if (const char* portString = g_getenv("BB10_ENGINE_PORT"))
        port = (guint)g_ascii_strtoull(portString, NULL, 10);

    GError* error = NULL;
    service->server = soup_server_new("server-header", "bb10-engine/1.0", NULL);
    if (!soup_server_listen_local(service->server, port, SOUP_SERVER_LISTEN_IPV4_ONLY, &error)) {
        g_printerr("bb10-engine: listen failed: %s\n", error ? error->message : "unknown");
        return 1;
    }

    GSList* uris = soup_server_get_uris(service->server);
    guint boundPort = 0;
    if (uris) {
        GUri* uri = (GUri*)uris->data;
        boundPort = g_uri_get_port(uri);
        g_slist_free_full(uris, (GDestroyNotify)g_uri_unref);
    }

    service->token = g_uuid_string_random();
    const char* fixedToken = g_getenv("BB10_ENGINE_TOKEN");
    if (fixedToken && *fixedToken) {
        g_free(service->token);
        service->token = g_strdup(fixedToken);
    }

    const char* infoPath = g_getenv("BB10_ENGINE_INFO");
    if (infoPath && *infoPath) {
        gchar* info = g_strdup_printf("{\"port\":%u,\"token\":\"%s\",\"pid\":%d}\n",
            boundPort, service->token, (int)getpid());
        g_file_set_contents(infoPath, info, -1, NULL);
        g_free(info);
    }

    soup_server_add_handler(service->server, "/health", health_handler, NULL, NULL);
    soup_server_add_handler(service->server, "/state", state_handler, NULL, NULL);
    soup_server_add_handler(service->server, "/call", call_handler, NULL, NULL);
    soup_server_add_websocket_handler(service->server, "/events", NULL, NULL, websocket_handler, NULL, NULL);

    /* Windowed mode is the Gate 1 default.  Set BB10_ENGINE_HEADLESS=1 for
     * offscreen-only tests and snapshot generation. */
    if (g_getenv("BB10_ENGINE_HEADLESS"))
        g_setenv("BB10_NO_WINDOW", "1", TRUE);
    else
        g_unsetenv("BB10_NO_WINDOW");
    /* Our input path forwards DOM TouchEvents itself and synthesizes scroll/tap
     * immediatelly; keep WPE's gesture controller from generating a second
     * scroll/click from the same touches. */
    g_setenv("BB10_DIRECT_TOUCH_MODE", "1", TRUE);
    g_printerr("bb10-engine: creating display\n");
    service->display = wpe_display_bb10_new(NULL, NULL, &error);
    g_printerr("bb10-engine: display=%p\n", (void*)service->display);
    if (!service->display) {
        g_printerr("bb10-engine: display failed: %s\n", error ? error->message : "unknown");
        return 1;
    }

    /* Each view's per-view display owns its page window, so its input is
     * pumped by start_view_input() after the view is created. */

    g_printerr("bb10-engine: JSC heap caps gcMaxHeapSize=%s maxHeapMultiple=%s\n",
        g_getenv("JSC_gcMaxHeapSize") ? g_getenv("JSC_gcMaxHeapSize") : "default",
        g_getenv("JSC_maxHeapSizeAsRAMSizeMultiple") ? g_getenv("JSC_maxHeapSizeAsRAMSizeMultiple") : "default");
    g_printerr("bb10-engine: creating settings\n");
    service->settings = webkit_settings_new();
    // The back/forward page cache keeps whole documents alive.  It preserves
    // page state for instant Back/Forward, at ~20 MB per view on the Classic.
    // Default off on the low-memory device; BB10_PAGE_CACHE=1 opts in.
    const char* pageCacheEnv = g_getenv("BB10_PAGE_CACHE");
    webkit_settings_set_enable_page_cache(service->settings,
        !(pageCacheEnv && atoi(pageCacheEnv) == 0));
    webkit_settings_set_allow_file_access_from_file_urls(service->settings, TRUE);
    webkit_settings_set_allow_universal_access_from_file_urls(service->settings, TRUE);
    webkit_settings_set_enable_webgl(service->settings, FALSE);
    webkit_settings_set_enable_2d_canvas_acceleration(service->settings, FALSE);

    g_printerr("bb10-engine: listening on 127.0.0.1:%u\n", boundPort);

    loop = g_main_loop_new(NULL, FALSE);
    GSource* signalSource = g_unix_signal_source_new(SIGTERM);
    g_source_set_callback(signalSource, quit_on_signal, NULL, NULL);
    g_source_attach(signalSource, NULL);
    g_source_unref(signalSource);
    GSource* intSource = g_unix_signal_source_new(SIGINT);
    g_source_set_callback(intSource, quit_on_signal, NULL, NULL);
    g_source_attach(intSource, NULL);
    g_source_unref(intSource);

    g_timeout_add(1000, watchdog_tick, NULL);
    if (expectedParent > 0)
        g_timeout_add(2000, parent_tick, NULL);

    guint inputPort = 8766;
    if (const char* inputPortString = g_getenv("BB10_INPUT_PORT"))
        inputPort = (guint)g_ascii_strtoull(inputPortString, NULL, 10);
    int inputFd = socket(AF_INET, SOCK_DGRAM, 0);
    if (inputFd >= 0) {
        int inputFlags = fcntl(inputFd, F_GETFL, 0);
        if (inputFlags >= 0)
            fcntl(inputFd, F_SETFL, inputFlags | O_NONBLOCK);
        struct sockaddr_in address;
        memset(&address, 0, sizeof address);
        address.sin_family = AF_INET;
        address.sin_port = htons((guint16)inputPort);
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (bind(inputFd, (struct sockaddr*)&address, sizeof address) == 0) {
            g_unix_fd_add(inputFd, G_IO_IN, udp_input_cb, NULL);
            g_printerr("bb10-engine: input forwarding on 127.0.0.1:%u\n", inputPort);
        } else {
            g_printerr("bb10-engine: input socket bind failed: %s\n", g_strerror(errno));
            close(inputFd);
        }
    }

    create_host_ui_view();
    g_timeout_add(250, app_lifecycle_tick, NULL);

    g_main_loop_run(loop);

    for (GList* item = service->clients; item; item = item->next)
        g_object_unref(item->data);
    g_list_free(service->clients);
    g_hash_table_destroy(service->views);
    g_object_unref(service->server);
    if (service->display)
        g_object_unref(service->display);
    g_clear_object(&service->settings);
    g_free(service->token);
    g_free(service->pendingPopupURL);
    g_free(service);
    return 0;
}
