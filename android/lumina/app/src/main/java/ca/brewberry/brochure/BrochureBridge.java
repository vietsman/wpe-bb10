package ca.brewberry.brochure;

import android.annotation.SuppressLint;
import android.app.Activity;
import android.app.DownloadManager;
import android.content.ClipData;
import android.Manifest;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.ContentValues;
import android.database.Cursor;
import android.graphics.Rect;
import android.provider.MediaStore;
import android.view.PixelCopy;
import android.content.pm.ShortcutInfo;
import android.content.pm.ShortcutManager;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.graphics.drawable.Icon;
import android.os.Build;
import android.content.pm.ResolveInfo;
import android.net.Uri;
import android.net.http.SslError;
import android.os.Environment;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.print.PrintAttributes;
import android.print.PrintDocumentAdapter;
import android.print.PrintManager;
import android.webkit.CookieManager;
import android.webkit.GeolocationPermissions;
import android.webkit.HttpAuthHandler;
import android.webkit.SslErrorHandler;
import android.webkit.URLUtil;
import android.webkit.ValueCallback;
import android.os.Message;
import android.util.Log;

import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.regex.Matcher;
import java.util.regex.Pattern;
import android.view.MotionEvent;
import android.view.View;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.WindowManager;
import android.view.ViewGroup;
import android.view.inputmethod.InputMethodManager;
import android.webkit.ConsoleMessage;
import android.webkit.DownloadListener;
import android.webkit.JavascriptInterface;
import android.webkit.JsPromptResult;
import android.webkit.JsResult;
import android.webkit.WebChromeClient;
import android.webkit.WebResourceError;
import android.webkit.WebResourceRequest;
import android.webkit.WebResourceResponse;
import android.webkit.WebSettings;
import android.webkit.SslErrorHandler;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.FrameLayout;

import org.json.JSONArray;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.atomic.AtomicInteger;

/**
 * Android side of the Brochure chrome.
 *
 * The UI is a WebView running our own HTML/CSS/JS (the stock BB10 chrome
 * styles with a new script).  This class exposes a small, Android-shaped API
 * to that page as window.Brochure and pushes page events back through
 * window.BrochureEvents.dispatch(name, json).  There is no BB10 method contract
 * here.
 */
public class BrochureBridge {

    private static final String TAG = "BrochureBridge";

    private final Activity activity;
    private String pendingUrl;
    private final WebView chromeView;
    private final FrameLayout pageContainer;
    private final ExecutorService suggestionExecutor = Executors.newSingleThreadExecutor();
    private final Handler mainHandler = new Handler(Looper.getMainLooper());
    private final Map<Integer, Tab> tabs = new HashMap<>();
    private final AtomicInteger nextTabId = new AtomicInteger(1);
    private final AtomicInteger nextDialogId = new AtomicInteger(1);
    private volatile boolean urlFieldFocused;
    // Pointer targeting: an overlay (menu/screen/dialog) is open, and the top
    // of the action bar in window coordinates.  Pushed by the chrome.
    private volatile boolean pointerOverlay;
    private volatile int pointerBarTop = Integer.MAX_VALUE;
    private final Map<Integer, JsResult> pendingDialogs = new HashMap<>();
    private final Map<Integer, SslErrorHandler> pendingSsl = new HashMap<>();
    private final Map<Integer, HttpAuthHandler> pendingAuth = new HashMap<>();
    private static final int GEO_REQUEST = 1001;
    private String pendingGeoOrigin;
    private GeolocationPermissions.Callback pendingGeoCallback;
    private final BrochureStore store;
    private final java.util.concurrent.ExecutorService storeExecutor =
            java.util.concurrent.Executors.newSingleThreadExecutor();
    private Tab active;
    private boolean overlayVisible;
    private long forwardedDownTime;

    /**
     * Content area height in design units: the 720 panel minus the 30px
     * minimized address bar (the stock #mini-bar).  The full 80px action bar
     * overlays the bottom of the content when expanded, exactly as on BB10.
     */
    static final int CONTENT_WIDTH = 720;
    static final int CONTENT_HEIGHT = 690;

    /**
     * Puts the browsing content in front of the chrome, or the chrome in front
     * when no page is showing.  The chrome WebView is a full-screen sibling of
     * the page container, so lifting a page above it requires bringing the
     * whole container forward - bringing the page WebView itself to front only
     * reorders it inside its own container.
     */
    private void restoreContentFront() {
        if (active != null && active.webView != null
                && active.webView.getVisibility() == View.VISIBLE) {
            // Let the action bar finish its 300ms slide before the page covers
            // it, so hiding looks as smooth as showing.  Touches in the
            // meantime still reach the chrome and are forwarded to the page.
            pageContainer.postDelayed(() -> {
                if (!overlayVisible && active != null && active.webView != null
                        && active.webView.getVisibility() == View.VISIBLE)
                    pageContainer.bringToFront();
            }, 320);
        } else {
            chromeView.bringToFront();
        }
    }
    private String pendingPopupUrl = "";
    private String lastRecordedUrl = "";
    private long lastRecordedAt;

    void setPendingUrl(String url) {
        pendingUrl = url;
    }

    /** The URL a home-screen shortcut launched us with, consumed once. */
    @JavascriptInterface
    public String takePendingUrl() {
        String url = pendingUrl;
        pendingUrl = null;
        return url == null ? "" : url;
    }

    BrochureBridge(Activity activity, WebView chromeView, FrameLayout pageContainer) {
        this.activity = activity;
        this.chromeView = chromeView;
        this.pageContainer = pageContainer;
        this.store = new BrochureStore(activity);
        CookieManager.getInstance().setAcceptCookie(!"false".equals(store.getSetting("accept_cookies")));
        if (store.getSettingBoolean("look_lock"))
            activity.getWindow().addFlags(WindowManager.LayoutParams.FLAG_SECURE);
    }

    // ------------------------------------------------------------- JS API

    @JavascriptInterface
    public String getPlatformInfo() {
        return "{\"width\":720,\"height\":720,\"density\":"
                + activity.getResources().getDisplayMetrics().density
                + ",\"sdk\":" + android.os.Build.VERSION.SDK_INT + "}";
    }

    // ------------------------------------------------------------- storage

    @JavascriptInterface
    public String getStartPageData() {
        return "{\"bookmarks\":" + store.bookmarksJson()
                + ",\"frecent\":" + store.frecentJson(9)
                + ",\"recent\":" + store.recentJson(9) + "}";
    }

    @JavascriptInterface
    public String getBookmarks() {
        return store.bookmarksJson();
    }

    @JavascriptInterface
    public void addBookmark(String url, String title, String tags) {
        store.addBookmark(url, title, tags);
    }

    @JavascriptInterface
    public void copyText(String text) {
        ClipboardManager clipboard = (ClipboardManager) activity.getSystemService(Context.CLIPBOARD_SERVICE);
        clipboard.setPrimaryClip(ClipData.newPlainText("text", text == null ? "" : text));
    }

    @JavascriptInterface
    public void removeBookmark(String url) {
        store.removeBookmark(url);
    }

    @JavascriptInterface
    public boolean isBookmarked(String url) {
        return store.isBookmarked(url);
    }

    @JavascriptInterface
    public String getHistory() {
        return store.historyJson(500);
    }

    @JavascriptInterface
    public void deleteHistoryEntry(long id) {
        store.deleteHistory(id);
    }

    @JavascriptInterface
    public void deleteHistoryUrl(String url) {
        store.deleteHistoryUrl(url);
    }

    @JavascriptInterface
    public void clearHistory() {
        store.clearHistory();
    }

    @JavascriptInterface
    public String getSettings() {
        return store.settingsJson();
    }

    @JavascriptInterface
    public void setSetting(String key, String value) {
        store.setSetting(key, value);
    }

    /** Records a visit from the chrome (page loads are recorded natively). */
    @JavascriptInterface
    public void recordVisit(String url, String title) {
        if (store.getSettingBoolean("save_history"))
            store.recordVisit(url, title);
    }

    @JavascriptInterface
    public int createTab() {
        return createTabInternal(false);
    }

    @JavascriptInterface
    public int createPrivateTab() {
        return createTabInternal(true);
    }

    private int createTabInternal(boolean isPrivate) {
        int[] result = new int[1];
        runOnUiAndWait(() -> {
            int id = nextTabId.getAndIncrement();
            Tab tab = new Tab(id, isPrivate);
            WebView webView = new WebView(activity);
            configurePage(webView, tab);
            // The page occupies the content area above the minimized address
            // bar.  The expanded action bar overlays the bottom of the page,
            // as on BB10, so the page never extends under the mini bar.
            FrameLayout.LayoutParams params = new FrameLayout.LayoutParams(720, CONTENT_HEIGHT);
            pageContainer.addView(webView, 0, params);
            tab.webView = webView;
            tab.width = 720;
            tab.height = CONTENT_HEIGHT;
            tabs.put(id, tab);
            webView.loadUrl("about:blank");
            result[0] = id;
        });
        return result[0];
    }

    @JavascriptInterface
    public void closeTab(int id) {
        Tab tab = tabs.remove(id);
        if (tab == null)
            return;
        if (active == tab)
            active = null;
        WebView webView = tab.webView;
        tab.webView = null;
        boolean privateTab = tab.isPrivate;
        runOnUiAndWait(() -> {
            if (webView != null) {
                pageContainer.removeView(webView);
                webView.destroy();
            }
            // Best effort private mode: once the last tab is a private one,
            // drop the shared WebView data.  With other tabs open the shared
            // cookie jar stays, as on any WebView-based browser.
            if (privateTab && tabs.isEmpty()) {
                android.webkit.CookieManager.getInstance().removeAllCookies(null);
                android.webkit.WebStorage.getInstance().deleteAllData();
                chromeView.clearCache(true);
            }
        });
        dispatch("tabClosed", "{\"id\":" + id + "}");
    }

    @JavascriptInterface
    public void selectTab(int id) {
        Tab tab = tabs.get(id);
        if (tab == null)
            return;
        active = tab;
        CookieManager.getInstance().setAcceptCookie(
                !tab.isPrivate && !"false".equals(store.getSetting("accept_cookies")));
        runOnUiAndWait(() -> {
            boolean pauseBackground = !"false".equals(store.getSetting("pause_tabs"));
            for (Tab candidate : tabs.values()) {
                WebView webView = candidate.webView;
                if (webView == null)
                    continue;
                boolean isActive = candidate == tab;
                webView.setVisibility(isActive ? View.VISIBLE : View.GONE);
                // Background tabs stop rendering (and their renderers drop
                // to a reclaimable priority) unless the person turned the
                // option off.  Note: Chromium throttles hidden pages' timers
                // regardless; onPause stops their drawing work.
                if (isActive)
                    webView.onResume();
                else if (pauseBackground)
                    webView.onPause();
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
                    if (pauseBackground && !isActive)
                        webView.setRendererPriorityPolicy(WebView.RENDERER_PRIORITY_WAIVED, true);
                    else
                        webView.setRendererPriorityPolicy(WebView.RENDERER_PRIORITY_IMPORTANT, false);
                }
            }
            tab.webView.bringToFront();
            if (!overlayVisible)
                restoreContentFront();
        });
        dispatch("tabSelected", "{\"id\":" + id + "}");
    }

    @JavascriptInterface
    public void loadUrl(int id, String url) {
        Tab tab = tabs.get(id);
        if (tab == null || tab.webView == null)
            return;
        if (url != null && url.startsWith("brochure:js ")) {
            // Development helper: run JavaScript in the active page.
            final String script = url.substring("brochure:js ".length());
            runOnUi(() -> tab.webView.evaluateJavascript(script, null));
            return;
        }
        if (url != null && !url.contains("://") && !url.startsWith("about:") && !url.startsWith("file:")) {
            if (looksLikeHost(url)) {
                // Try HTTPS first like a normal browser; fall back to HTTP if
                // the secure connection cannot be made.
                tab.httpFallback = "http://" + url;
                url = "https://" + url;
            } else {
                url = searchUrl(url);
            }
        } else {
            tab.httpFallback = null;
        }
        Log.d(TAG, "loadUrl id=" + id + " url=" + url);
        final String target = url;
        runOnUi(() -> {
            Map<String, String> headers = requestHeaders();
            if (headers == null)
                tab.webView.loadUrl(target);
            else
                tab.webView.loadUrl(target, headers);
        });
    }

    /** Goes back in the active page if it can; used by the Android back button. */
    boolean goBackInActivePage() {
        Tab tab = active;
        if (tab == null || tab.webView == null || !tab.webView.canGoBack())
            return false;
        tab.webView.goBack();
        return true;
    }

    @JavascriptInterface
    public void goBack(int id) {
        Tab tab = tabs.get(id);
        if (tab != null && tab.webView != null)
            runOnUi(() -> tab.webView.goBack());
    }

    @JavascriptInterface
    public void goForward(int id) {
        Tab tab = tabs.get(id);
        if (tab != null && tab.webView != null)
            runOnUi(() -> tab.webView.goForward());
    }

    @JavascriptInterface
    public void reload(int id) {
        Tab tab = tabs.get(id);
        if (tab != null && tab.webView != null)
            runOnUi(() -> tab.webView.reload());
    }

    @JavascriptInterface
    public void share(String url, String title) {
        if (url == null || url.isEmpty())
            return;
        Intent send = new Intent(Intent.ACTION_SEND);
        send.setType("text/plain");
        send.putExtra(Intent.EXTRA_SUBJECT, title == null ? "" : title);
        send.putExtra(Intent.EXTRA_TEXT, url);
        Intent chooser = Intent.createChooser(send, null);
        runOnUi(() -> activity.startActivity(chooser));
    }

    private Intent viewIntent(String url) {
        if (url == null || url.isEmpty())
            return null;
        Intent view = new Intent(Intent.ACTION_VIEW, Uri.parse(url));
        return view.resolveActivity(activity.getPackageManager()) == null ? null : view;
    }

    /** The label of the app that handles the URL, or "" when there is none. */
    @JavascriptInterface
    public String resolveAppLabel(String url) {
        Intent view = viewIntent(url);
        if (view == null)
            return "";
        ResolveInfo info = activity.getPackageManager().resolveActivity(view, 0);
        if (info == null || info.activityInfo == null)
            return "";
        CharSequence label = info.activityInfo.loadLabel(activity.getPackageManager());
        return label == null ? "" : label.toString();
    }

    @JavascriptInterface
    public boolean addToHomeScreen(String url, String title) {
        if (url == null || url.isEmpty())
            return false;
        String host = Uri.parse(url).getHost();
        String label = title == null || title.trim().isEmpty()
                ? (host == null ? url : host) : title.trim();
        Intent open = new Intent(activity, BrochureActivity.class);
        open.setAction(BrochureActivity.ACTION_OPEN_URL);
        open.putExtra(BrochureActivity.EXTRA_URL, url);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            ShortcutManager manager = activity.getSystemService(ShortcutManager.class);
            if (manager == null || !manager.isRequestPinShortcutSupported())
                return false;
            ShortcutInfo shortcut = new ShortcutInfo.Builder(activity, "url-" + url.hashCode())
                    .setShortLabel(label.length() > 24 ? label.substring(0, 24) : label)
                    .setLongLabel(label)
                    .setIcon(Icon.createWithResource(activity, R.drawable.app_icon))
                    .setIntent(open)
                    .build();
            manager.requestPinShortcut(shortcut, null);
            return true;
        }
        Intent install = new Intent("com.android.launcher.action.INSTALL_SHORTCUT");
        install.putExtra(Intent.EXTRA_SHORTCUT_INTENT, open);
        install.putExtra(Intent.EXTRA_SHORTCUT_NAME, label);
        install.putExtra(Intent.EXTRA_SHORTCUT_ICON_RESOURCE,
                Intent.ShortcutIconResource.fromContext(activity, R.drawable.app_icon));
        install.putExtra("duplicate", false);
        activity.sendBroadcast(install);
        return true;
    }

    @JavascriptInterface
    public boolean openInApp(String url) {
        Intent view = viewIntent(url);
        if (view == null)
            return false;
        runOnUi(() -> activity.startActivity(view));
        return true;
    }

    @JavascriptInterface
    public void stop(int id) {
        Tab tab = tabs.get(id);
        if (tab != null && tab.webView != null)
            runOnUi(() -> tab.webView.stopLoading());
    }

    @JavascriptInterface
    public void setGeometry(int id, int x, int y, int width, int height) {
        Tab tab = tabs.get(id);
        if (tab == null || tab.webView == null)
            return;
        tab.x = x;
        tab.y = y;
        tab.width = width;
        tab.height = height;
        runOnUi(() -> {
            ViewGroup.LayoutParams params = tab.webView.getLayoutParams();
            if (params instanceof FrameLayout.LayoutParams) {
                FrameLayout.LayoutParams layout = (FrameLayout.LayoutParams) params;
                layout.leftMargin = x;
                layout.topMargin = y;
                layout.width = width;
                layout.height = height;
                tab.webView.setLayoutParams(layout);
            }
        });
    }

    @JavascriptInterface
    public String getViewport(int id) {
        Tab tab = tabs.get(id);
        if (tab == null)
            return "{\"x\":0,\"y\":0,\"width\":720,\"height\":720}";
        return "{\"x\":" + tab.x + ",\"y\":" + tab.y + ",\"width\":" + tab.width
                + ",\"height\":" + tab.height + "}";
    }

    @JavascriptInterface
    public void setPageVisible(int id, boolean visible) {
        Tab tab = tabs.get(id);
        Log.d(TAG, "setPageVisible id=" + id + " visible=" + visible + " tab=" + (tab != null));
        if (tab == null || tab.webView == null)
            return;
        runOnUi(() -> {
            tab.webView.setVisibility(visible ? View.VISIBLE : View.INVISIBLE);
            if (visible)
                tab.webView.onResume();
            else if (!"false".equals(store.getSetting("pause_tabs")))
                tab.webView.onPause();
            if (!overlayVisible)
                restoreContentFront();
        });
    }

    /**
     * Slides every page horizontally, as BB10 does when the tab menu (right)
     * or overflow menu (left) is revealed.  Stored so new tabs start in the
     * same position.
     */
    @JavascriptInterface
    public void setPageOffset(int offset) {
        // One animator on the page container instead of one per WebView:
        // the whole page area slides as a single composited transform.
        runOnUi(() -> {
            pageContainer.animate().cancel();
            pageContainer.animate().translationX(offset).setDuration(300).start();
        });
    }

    /**
     * Forwards the ongoing chrome gesture to the active page WebView.  Used
     * when a touch on the page area first contracts the action bar: the same
     * gesture then scrolls/drags the page instead of being swallowed.
     * action: 0 down, 1 up, 2 move, 3 cancel; coordinates in physical px.
     */
    @JavascriptInterface
    public void forwardTouch(int action, float x, float y) {
        runOnUi(() -> {
            Tab tab = active;
            if (tab == null || tab.webView == null)
                return;
            long now = android.os.SystemClock.uptimeMillis();
            int eventAction;
            switch (action) {
                case 0:
                    forwardedDownTime = now;
                    eventAction = MotionEvent.ACTION_DOWN;
                    break;
                case 1:
                    eventAction = MotionEvent.ACTION_UP;
                    break;
                case 3:
                    eventAction = MotionEvent.ACTION_CANCEL;
                    break;
                default:
                    eventAction = MotionEvent.ACTION_MOVE;
                    break;
            }
            MotionEvent event = MotionEvent.obtain(forwardedDownTime, now, eventAction, x, y, 0);
            tab.webView.dispatchTouchEvent(event);
            event.recycle();
        });
    }

    // ------------------------------------------------------ virtual pointer

    // The Classic's trackpad is configured as a trackball (see its IDC file),
    // so it arrives as DPAD keys.  BrochureActivity turns those into a pointer
    // drawn over the UI and replayed here as real mouse events into whichever
    // WebView is in front - the stock browser's cursor behaviour.

    @JavascriptInterface
    public void setPointerState(boolean overlayOpen, int barTop) {
        pointerOverlay = overlayOpen;
        pointerBarTop = barTop;
    }

    /**
     * The WebView under the pointer: any open overlay wins, then the action
     * bar, then the page (the stock browser's pointer works everywhere).
     */
    private WebView pointerTarget(float windowY) {
        if (pointerOverlay)
            return chromeView;
        if (windowY >= pointerBarTop)
            return chromeView;
        Tab tab = active;
        return tab != null && tab.webView != null ? tab.webView : chromeView;
    }

    void hoverAt(float windowX, float windowY) {
        long now = SystemClock.uptimeMillis();
        sendMouse(pointerTarget(windowY), MotionEvent.ACTION_HOVER_MOVE, windowX, windowY, 0, now);
    }

    void clickAt(float windowX, float windowY) {
        WebView target = pointerTarget(windowY);
        if (target == null)
            return;
        int[] location = new int[2];
        target.getLocationInWindow(location);
        float x = windowX - location[0];
        float y = windowY - location[1];
        // Synthesized mouse presses never reach the renderer, so activate the
        // element under the pointer in the page itself.  Coordinates are
        // scaled from view px to CSS px (the page may be zoomed out).
        String script = "(function(){"
                + "var w=" + target.getWidth() + ";"
                + "var cw=document.documentElement.clientWidth||w;"
                + "var s=w/cw;"
                + "var x=" + x + "*s, y=" + y + "*s;"
                + "var e=document.elementFromPoint(x,y);"
                + "if(!e) return;"
                + "try{e.focus();}catch(err){}"
                + "var o={bubbles:true,cancelable:true,clientX:x,clientY:y,button:0,view:window};"
                + "e.dispatchEvent(new MouseEvent('mousedown',o));"
                + "e.dispatchEvent(new MouseEvent('mouseup',o));"
                + "e.click();"
                + "})()";
        target.evaluateJavascript(script, null);
    }

    private MotionEvent makeMouse(int action, float windowX, float windowY,
            int buttonState, long downTime, WebView target) {
        int[] location = new int[2];
        target.getLocationInWindow(location);
        MotionEvent.PointerProperties properties = new MotionEvent.PointerProperties();
        properties.id = 0;
        properties.toolType = MotionEvent.TOOL_TYPE_MOUSE;
        MotionEvent.PointerCoords coords = new MotionEvent.PointerCoords();
        coords.x = windowX - location[0];
        coords.y = windowY - location[1];
        coords.pressure = 1;
        coords.size = 1;
        return MotionEvent.obtain(downTime, SystemClock.uptimeMillis(), action, 1,
                new MotionEvent.PointerProperties[] { properties },
                new MotionEvent.PointerCoords[] { coords },
                0, buttonState, 1f, 1f, 0, 0, InputDevice.SOURCE_MOUSE, 0);
    }

    private boolean sendMouse(WebView target, int action, float windowX, float windowY,
            int buttonState, long downTime) {
        if (target == null)
            return false;
        MotionEvent event = makeMouse(action, windowX, windowY, buttonState, downTime, target);
        boolean handled;
        if (action == MotionEvent.ACTION_HOVER_MOVE || action == MotionEvent.ACTION_HOVER_ENTER)
            handled = target.dispatchGenericMotionEvent(event);
        else
            handled = target.dispatchTouchEvent(event);
        Log.d(TAG, "mouse action=" + action + " handled=" + handled);
        event.recycle();
        return handled;
    }

    @JavascriptInterface
    public void setOverlayVisible(boolean visible) {
        overlayVisible = visible;
        runOnUi(() -> {
            if (visible)
                chromeView.bringToFront();
            else
                restoreContentFront();
        });
    }

    @JavascriptInterface
    public void showKeyboard(boolean show) {
        runOnUi(() -> {
            InputMethodManager imm = (InputMethodManager) activity.getSystemService(Context.INPUT_METHOD_SERVICE);
            // The URL field and in-page find live in the chrome WebView; page
            // inputs are handled by their own WebView.  (Focus is moved by the
            // bar touch handler, not here: requesting it while the field gains
            // focus made the WebView blur the field again.)
            if (show)
                imm.showSoftInput(chromeView, InputMethodManager.SHOW_FORCED);
            else
                imm.hideSoftInputFromWindow(chromeView.getWindowToken(), 0);
        });
    }

    boolean isUrlFieldFocused() {
        return urlFieldFocused;
    }

    @JavascriptInterface
    public void setUrlFieldFocused(boolean focused) {
        urlFieldFocused = focused;
        // Do NOT reorder the views here.  The page WebView only covers the
        // content rectangle, and the URL bar is outside it, so the chrome can
        // take focus without being brought in front (which would swallow page
        // touches).  Overlays use setOverlayVisible instead.
        runOnUi(() -> {
            // requestFocus() re-dispatches focus into the DOM, which fires the
            // urlfield focus handler again - only move focus when it differs.
            if (focused) {
                if (!chromeView.hasFocus())
                    chromeView.requestFocus();
            } else if (active != null && active.webView != null) {
                if (!active.webView.hasFocus())
                    active.webView.requestFocus();
            }
        });
    }

    @JavascriptInterface
    public void dialogResponse(int handle, boolean accepted, String text) {
        JsResult result;
        synchronized (pendingDialogs) {
            result = pendingDialogs.remove(handle);
        }
        if (result == null)
            return;
        runOnUi(() -> {
            if (result instanceof JsPromptResult) {
                if (accepted)
                    ((JsPromptResult) result).confirm(text == null ? "" : text);
                else
                    ((JsPromptResult) result).cancel();
            } else if (accepted) {
                result.confirm();
            } else {
                result.cancel();
            }
        });
    }

    @JavascriptInterface
    public void contextMenuResponse(String action) {
        Tab tab = active;
        if (tab == null)
            return;
        switch (action) {
            case "OpenLink":
                if (tab.contextLink != null)
                    loadUrl(tab.id, tab.contextLink);
                break;
            case "OpenLinkInNewTab": {
                int id = createTab();
                if (tab.contextLink != null)
                    loadUrl(id, tab.contextLink);
                break;
            }
            case "CopyLink":
            case "CopyImageLink": {
                String value = action.equals("CopyLink") ? tab.contextLink : tab.contextImage;
                if (value != null) {
                    ClipboardManager clipboard = (ClipboardManager) activity.getSystemService(Context.CLIPBOARD_SERVICE);
                    clipboard.setPrimaryClip(ClipData.newPlainText("url", value));
                }
                break;
            }
            case "SaveLinkAs":
            case "SaveImage": {
                String value = action.equals("SaveLinkAs") ? tab.contextLink : tab.contextImage;
                if (value != null)
                    startDownload(value, null, null);
                break;
            }
            case "ViewImage":
                if (tab.contextImage != null)
                    loadUrl(tab.id, tab.contextImage);
                break;
            case "Copy":
                runOnUi(() -> tab.webView.evaluateJavascript("document.execCommand('copy')", null));
                break;
            case "Cut":
                runOnUi(() -> tab.webView.evaluateJavascript("document.execCommand('cut')", null));
                break;
            case "Paste":
                runOnUi(() -> {
                    ClipboardManager clipboard = (ClipboardManager) activity.getSystemService(Context.CLIPBOARD_SERVICE);
                    CharSequence text = clipboard.getPrimaryClip() != null
                            && clipboard.getPrimaryClip().getItemCount() > 0
                            ? clipboard.getPrimaryClip().getItemAt(0).coerceToText(activity) : "";
                    tab.webView.evaluateJavascript(
                            "document.execCommand('insertText', false, " + JSONObject.quote(text.toString()) + ")", null);
                });
                break;
            case "SelectAll":
                runOnUi(() -> tab.webView.evaluateJavascript("document.execCommand('selectAll')", null));
                break;
            default:
                break;
        }
    }

    @JavascriptInterface
    public void log(String message) {
        Log.d(TAG, message == null ? "" : message);
    }

    // ----------------------------------------------------------- page setup

    /**
     * Identifies the app without pretending to be another browser: the real
     * engine string stays, "Brochure/<WebView version>" is appended.  Desktop
     * mode swaps the platform part for a desktop one (Jelly's approach).
     */
    private void applyUserAgent(WebSettings settings) {
        String defaultUserAgent = WebSettings.getDefaultUserAgent(activity);
        if (store.getSettingBoolean("desktop_mode")) {
            Matcher desktop = Pattern.compile("([^)]+ \\()([^)]+)(\\) .*)").matcher(defaultUserAgent);
            if (desktop.matches())
                settings.setUserAgentString(desktop.group(1) + "X11; Linux x86_64"
                        + desktop.group(3).replace(" Mobile ", " "));
            else
                settings.setUserAgentString("Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36"
                        + " (KHTML, like Gecko) Chrome/37.0.2049.0 Safari/537.36");
            settings.setLoadWithOverviewMode(true);
            return;
        }
        String engineVersion = appVersion();
        Matcher chrome = Pattern.compile("Chrome/([0-9.]+)").matcher(defaultUserAgent);
        if (chrome.find())
            engineVersion = chrome.group(1);
        // Drop the "wv" token: it marks the UA as an embedded WebView, and
        // Brochure is a standalone browser (Jelly does the same).
        String mobileUserAgent = defaultUserAgent.replace("; wv", "");
        settings.setUserAgentString(mobileUserAgent + " Brochure/" + engineVersion);
        settings.setLoadWithOverviewMode(false);
    }

    private String appVersion() {
        try {
            return activity.getPackageManager()
                    .getPackageInfo(activity.getPackageName(), 0).versionName;
        } catch (PackageManager.NameNotFoundException error) {
            return "";
        }
    }

    @SuppressLint("SetJavaScriptEnabled")
    private void configurePage(WebView webView, Tab tab) {
        webView.setBackgroundColor(Color.WHITE);
        WebSettings settings = webView.getSettings();
        settings.setJavaScriptEnabled(!"false".equals(store.getSetting("page_javascript")));
        settings.setDomStorageEnabled(true);
        settings.setDatabaseEnabled(true);
        settings.setUseWideViewPort(true);
        settings.setLoadWithOverviewMode(false);
        settings.setSupportZoom(true);
        settings.setBuiltInZoomControls(false);
        settings.setMediaPlaybackRequiresUserGesture(true);
        // Identify the app without pretending to be another browser: the
        // real engine string stays, "Brochure/<WebView version>" is appended.
        applyUserAgent(settings);
        if (tab.isPrivate) {
            // Incognito, Jelly-style: no persistent web storage.
            settings.setDomStorageEnabled(false);
            settings.setDatabaseEnabled(false);
        }
        webView.setFindListener((activeMatchOrdinal, numberOfMatches, isDoneCounting) ->
                dispatchTab(tab, "findResult", "\"active\":" + activeMatchOrdinal
                        + ",\"matches\":" + numberOfMatches));
        webView.setWebViewClient(new PageClient(tab));
        webView.setWebChromeClient(new PageChromeClient(tab));
        webView.setOnScrollChangeListener((view, x, y, oldX, oldY) -> {
            Log.d(TAG, "page scroll y=" + y);
            // The action bar follows the scroll direction: scrolling up
            // (swipe down) reveals it, scrolling down (swipe up) hides it.
            // Ignore the layout-induced scroll events near the top of a fresh
            // page when revealing.
            if (y < oldY) {
                tab.scrollDown = 0;
                if (oldY > 100) {
                    tab.scrollUp += oldY - y;
                    if (tab.scrollUp > 30) {
                        tab.scrollUp = 0;
                        dispatch("scrollUp", "{}");
                    }
                }
            } else if (y > oldY) {
                tab.scrollUp = 0;
                tab.scrollDown += y - oldY;
                if (tab.scrollDown > 30) {
                    tab.scrollDown = 0;
                    dispatch("scrollDown", "{}");
                }
            } else {
                tab.scrollUp = 0;
                tab.scrollDown = 0;
            }
        });
        webView.setOnLongClickListener(view -> {
            WebView.HitTestResult hit = webView.getHitTestResult();
            if (hit == null)
                return false;
            tab.contextLink = hit.getType() == WebView.HitTestResult.SRC_ANCHOR_TYPE
                    || hit.getType() == WebView.HitTestResult.SRC_IMAGE_ANCHOR_TYPE
                    ? hit.getExtra() : null;
            tab.contextImage = hit.getType() == WebView.HitTestResult.IMAGE_TYPE
                    || hit.getType() == WebView.HitTestResult.SRC_IMAGE_ANCHOR_TYPE
                    ? hit.getExtra() : null;
            int type = hit.getType();
            if (type == WebView.HitTestResult.IMAGE_TYPE
                    || type == WebView.HitTestResult.SRC_IMAGE_ANCHOR_TYPE)
                dispatch("contextMenu", "{\"isImage\":true,\"src\":" + JSONObject.quote(tab.contextImage)
                        + ",\"url\":" + JSONObject.quote(tab.contextLink) + ",\"editable\":false,\"selection\":false}");
            else if (type == WebView.HitTestResult.SRC_ANCHOR_TYPE)
                dispatch("contextMenu", "{\"isImage\":false,\"url\":" + JSONObject.quote(tab.contextLink)
                        + ",\"editable\":false,\"selection\":false}");
            else if (type == WebView.HitTestResult.EDIT_TEXT_TYPE)
                dispatch("contextMenu", "{\"isImage\":false,\"editable\":true,\"selection\":false}");
            else
                return false;
            return true;
        });
        webView.setDownloadListener((url, userAgent, contentDisposition, mimetype, contentLength) ->
                dispatch("downloadRequest", "{\"url\":" + JSONObject.quote(url)
                        + ",\"contentDisposition\":" + JSONObject.quote(contentDisposition == null ? "" : contentDisposition)
                        + ",\"mimetype\":" + JSONObject.quote(mimetype == null ? "" : mimetype)
                        + ",\"filename\":" + JSONObject.quote(
                        URLUtil.guessFileName(url, contentDisposition, mimetype)) + "}"));
    }

    private void startDownload(String url, String contentDisposition, String mimeType) {
        String filename = URLUtil.guessFileName(url, contentDisposition, mimeType);
        try {
            DownloadManager manager = (DownloadManager) activity.getSystemService(Context.DOWNLOAD_SERVICE);
            DownloadManager.Request request = new DownloadManager.Request(Uri.parse(url));
            request.setNotificationVisibility(DownloadManager.Request.VISIBILITY_VISIBLE_NOTIFY_COMPLETED);
            request.setDestinationInExternalPublicDir(Environment.DIRECTORY_DOWNLOADS, filename);
            long id = manager.enqueue(request);
            dispatch("download", "{\"id\":" + id + ",\"url\":" + JSONObject.quote(url)
                    + ",\"filename\":" + JSONObject.quote(filename) + "}");
        } catch (Exception e) {
            Log.e(TAG, "download failed", e);
        }
    }

    // --------------------------------------------------------------- events

    private void dispatch(String name, String json) {
        if (chromeView == null)
            return;
        String script = "(function(){try{if(window.BrochureEvents)window.BrochureEvents.dispatch("
                + JSONObject.quote(name) + "," + JSONObject.quote(json) + ");}"
                + "catch(e){console.error('brochure dispatch '+e);}})()";
        mainHandler.post(() -> chromeView.evaluateJavascript(script, null));
    }

    private void dispatchTab(Tab tab, String name, String extra) {
        dispatch(name, "{\"id\":" + tab.id + ",\"url\":" + JSONObject.quote(tab.url)
                + ",\"title\":" + JSONObject.quote(tab.title)
                + ",\"canGoBack\":" + tab.canGoBack + ",\"canGoForward\":" + tab.canGoForward
                + ",\"security\":" + JSONObject.quote(tab.security)
                + (extra == null ? "" : "," + extra) + "}");
    }

    // -------------------------------------------------------------- helpers

    private static boolean looksLikeHost(String value) {
        return value.contains(".") && !value.contains(" ");
    }

    void onPermissionsResult(int requestCode, int[] grantResults) {
        if (requestCode != GEO_REQUEST || pendingGeoCallback == null)
            return;
        boolean granted = grantResults.length > 0
                && grantResults[0] == PackageManager.PERMISSION_GRANTED;
        pendingGeoCallback.invoke(pendingGeoOrigin, granted, false);
        pendingGeoCallback = null;
        pendingGeoOrigin = null;
    }

    @JavascriptInterface
    public void sslResponse(int id, boolean proceed) {
        SslErrorHandler handler;
        synchronized (pendingSsl) {
            handler = pendingSsl.remove(id);
        }
        if (handler == null)
            return;
        runOnUi(() -> {
            if (proceed)
                handler.proceed();
            else
                handler.cancel();
        });
    }

    @JavascriptInterface
    public void httpAuthResponse(int id, String username, String password, boolean login) {
        HttpAuthHandler handler;
        synchronized (pendingAuth) {
            handler = pendingAuth.remove(id);
        }
        if (handler == null)
            return;
        runOnUi(() -> {
            if (login)
                handler.proceed(username == null ? "" : username,
                        password == null ? "" : password);
            else
                handler.cancel();
        });
    }

    @JavascriptInterface
    public void downloadFile(String url, String contentDisposition, String mimeType) {
        startDownload(url, contentDisposition, mimeType);
    }

    @JavascriptInterface
    public String getDownloads() {
        JSONArray items = new JSONArray();
        DownloadManager manager = (DownloadManager) activity.getSystemService(Context.DOWNLOAD_SERVICE);
        try (Cursor cursor = manager.query(new DownloadManager.Query())) {
            int idCol = cursor.getColumnIndexOrThrow(DownloadManager.COLUMN_ID);
            int titleCol = cursor.getColumnIndexOrThrow(DownloadManager.COLUMN_TITLE);
            int statusCol = cursor.getColumnIndexOrThrow(DownloadManager.COLUMN_STATUS);
            int doneCol = cursor.getColumnIndexOrThrow(DownloadManager.COLUMN_BYTES_DOWNLOADED_SO_FAR);
            int sizeCol = cursor.getColumnIndexOrThrow(DownloadManager.COLUMN_TOTAL_SIZE_BYTES);
            int mimeCol = cursor.getColumnIndexOrThrow(DownloadManager.COLUMN_MEDIA_TYPE);
            while (cursor.moveToNext()) {
                JSONObject item = new JSONObject();
                item.put("id", cursor.getLong(idCol));
                item.put("title", cursor.getString(titleCol));
                item.put("status", cursor.getInt(statusCol));
                item.put("downloaded", cursor.getLong(doneCol));
                item.put("size", cursor.getLong(sizeCol));
                item.put("mime", cursor.getString(mimeCol));
                items.put(item);
            }
        } catch (Exception error) {
            Log.d(TAG, "downloads query failed " + error);
        }
        return items.toString();
    }

    @JavascriptInterface
    public void openDownload(long id) {
        DownloadManager manager = (DownloadManager) activity.getSystemService(Context.DOWNLOAD_SERVICE);
        try (Cursor cursor = manager.query(new DownloadManager.Query().setFilterById(id))) {
            if (!cursor.moveToFirst())
                return;
            int status = cursor.getInt(cursor.getColumnIndexOrThrow(DownloadManager.COLUMN_STATUS));
            String uri = cursor.getString(cursor.getColumnIndexOrThrow(DownloadManager.COLUMN_LOCAL_URI));
            String mime = cursor.getString(cursor.getColumnIndexOrThrow(DownloadManager.COLUMN_MEDIA_TYPE));
            if (status != DownloadManager.STATUS_SUCCESSFUL || uri == null)
                return;
            Intent view = new Intent(Intent.ACTION_VIEW);
            view.setDataAndType(Uri.parse(uri), mime == null ? "*/*" : mime);
            view.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
            activity.startActivity(view);
        } catch (Exception error) {
            Log.d(TAG, "open download failed " + error);
        }
    }

    @JavascriptInterface
    public void clearCookies() {
        CookieManager.getInstance().removeAllCookies(null);
        CookieManager.getInstance().flush();
        android.webkit.WebStorage.getInstance().deleteAllData();
    }

    /**
     * Shares the page.  With the "share_screenshot" setting the page area is
     * captured (PixelCopy, so composited content is real) and shared as PNG
     * through MediaStore; otherwise plain text.
     */
    @JavascriptInterface
    public void sharePage(int id) {
        Tab tab = tabs.get(id);
        if (tab == null || tab.webView == null)
            return;
        boolean withScreenshot = store.getSettingBoolean("share_screenshot");
        runOnUi(() -> {
            Intent send = new Intent(Intent.ACTION_SEND);
            send.setType("text/plain");
            send.putExtra(Intent.EXTRA_TEXT, tab.url);
            WebView webView = tab.webView;
            if (!withScreenshot || Build.VERSION.SDK_INT < Build.VERSION_CODES.O
                    || webView.getWidth() <= 0 || webView.getHeight() <= 0) {
                activity.startActivity(Intent.createChooser(send, null));
                return;
            }
            Bitmap bitmap = Bitmap.createBitmap(webView.getWidth(), webView.getHeight(),
                    Bitmap.Config.ARGB_8888);
            int[] location = new int[2];
            webView.getLocationInWindow(location);
            Rect rect = new Rect(location[0], location[1],
                    location[0] + webView.getWidth(), location[1] + webView.getHeight());
            try {
                PixelCopy.request(activity.getWindow(), rect, bitmap, result -> {
                    if (result == PixelCopy.SUCCESS) {
                        Uri uri = saveScreenshot(bitmap);
                        if (uri != null) {
                            send.setType("image/png");
                            send.putExtra(Intent.EXTRA_STREAM, uri);
                            send.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
                        }
                    }
                    activity.startActivity(Intent.createChooser(send, null));
                }, mainHandler);
            } catch (Exception error) {
                Log.d(TAG, "share screenshot failed " + error);
                activity.startActivity(Intent.createChooser(send, null));
            }
        });
    }

    private Uri saveScreenshot(Bitmap bitmap) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q)
            return null;
        try {
            ContentValues values = new ContentValues();
            values.put(MediaStore.Images.Media.DISPLAY_NAME,
                    "brochure-" + System.currentTimeMillis() + ".png");
            values.put(MediaStore.Images.Media.MIME_TYPE, "image/png");
            values.put(MediaStore.Images.Media.RELATIVE_PATH, Environment.DIRECTORY_PICTURES);
            values.put(MediaStore.Images.Media.IS_PENDING, 1);
            Uri uri = activity.getContentResolver()
                    .insert(MediaStore.Images.Media.EXTERNAL_CONTENT_URI, values);
            if (uri == null)
                return null;
            try (OutputStream out = activity.getContentResolver().openOutputStream(uri)) {
                bitmap.compress(Bitmap.CompressFormat.PNG, 70, out);
            }
            values.clear();
            values.put(MediaStore.Images.Media.IS_PENDING, 0);
            activity.getContentResolver().update(uri, values, null, null);
            return uri;
        } catch (Exception error) {
            Log.d(TAG, "screenshot save failed " + error);
            return null;
        }
    }

    @JavascriptInterface
    public void removeDownload(long id) {
        DownloadManager manager = (DownloadManager) activity.getSystemService(Context.DOWNLOAD_SERVICE);
        manager.remove(id);
    }

    @JavascriptInterface
    public void printPage(int id) {
        Tab tab = tabs.get(id);
        if (tab == null || tab.webView == null)
            return;
        runOnUi(() -> {
            String name = tab.title == null || tab.title.isEmpty() ? "document" : tab.title;
            PrintManager printManager = (PrintManager) activity.getSystemService(Context.PRINT_SERVICE);
            PrintDocumentAdapter adapter = tab.webView.createPrintDocumentAdapter(name);
            printManager.print(name, adapter, new PrintAttributes.Builder().build());
        });
    }

    @JavascriptInterface
    public void setDesktopMode(boolean on) {
        store.setSetting("desktop_mode", on ? "true" : "false");
        runOnUi(() -> {
            for (Tab candidate : tabs.values()) {
                if (candidate.webView != null)
                    applyUserAgent(candidate.webView.getSettings());
            }
            if (active != null && active.webView != null)
                active.webView.reload();
        });
    }

    @JavascriptInterface
    public void setAcceptCookies(boolean on) {
        store.setSetting("accept_cookies", on ? "true" : "false");
        CookieManager.getInstance().setAcceptCookie(on);
    }

    @JavascriptInterface
    public void setPageJavascript(boolean on) {
        store.setSetting("page_javascript", on ? "true" : "false");
        runOnUi(() -> {
            for (Tab candidate : tabs.values()) {
                if (candidate.webView != null)
                    candidate.webView.getSettings().setJavaScriptEnabled(on);
            }
            if (active != null && active.webView != null)
                active.webView.reload();
        });
    }

    @JavascriptInterface
    public void setLookLock(boolean on) {
        store.setSetting("look_lock", on ? "true" : "false");
        runOnUi(() -> {
            if (on)
                activity.getWindow().addFlags(WindowManager.LayoutParams.FLAG_SECURE);
            else
                activity.getWindow().clearFlags(WindowManager.LayoutParams.FLAG_SECURE);
        });
    }

    @JavascriptInterface
    public void findInPage(int id, String text) {
        Tab tab = tabs.get(id);
        if (tab == null || tab.webView == null)
            return;
        runOnUi(() -> {
            if (text == null || text.isEmpty())
                tab.webView.clearMatches();
            else
                tab.webView.findAllAsync(text);
        });
    }

    @JavascriptInterface
    public void findNext(int id, boolean forward) {
        Tab tab = tabs.get(id);
        if (tab == null || tab.webView == null)
            return;
        runOnUi(() -> tab.webView.findNext(forward));
    }

    @JavascriptInterface
    public void clearFind(int id) {
        Tab tab = tabs.get(id);
        if (tab == null || tab.webView == null)
            return;
        runOnUi(() -> tab.webView.clearMatches());
    }

    /**
     * Search suggestions for the address bar, fetched natively (the chrome
     * WebView cannot cross-origin fetch the providers) and delivered back as
     * a "suggestions" event.  Endpoints mirror Jelly's SuggestionProviders.
     */
    @JavascriptInterface
    public void fetchSuggestions(String query) {
        final String text = query == null ? "" : query.trim();
        if (text.isEmpty())
            return;
        suggestionExecutor.execute(() -> {
            String engine = store.getSetting("suggestion_provider");
            if (engine == null || engine.isEmpty())
                engine = store.getSetting("search_engine");
            String endpoint;
            if ("duckduckgo".equals(engine))
                endpoint = "https://duckduckgo.com/ac/?type=list&q=";
            else if ("bing".equals(engine))
                endpoint = "https://api.bing.com/osjson.aspx?query=";
            else
                endpoint = "https://suggestqueries.google.com/complete/search?client=firefox&q=";
            JSONArray items = new JSONArray();
            HttpURLConnection connection = null;
            try {
                connection = (HttpURLConnection) new URL(endpoint + Uri.encode(text)).openConnection();
                connection.setConnectTimeout(3000);
                connection.setReadTimeout(3000);
                connection.setRequestProperty("User-Agent", "Mozilla/5.0");
                try (InputStream in = connection.getInputStream()) {
                    byte[] buffer = new byte[4096];
                    StringBuilder body = new StringBuilder();
                    int read;
                    while ((read = in.read(buffer)) > 0)
                        body.append(new String(buffer, 0, read, StandardCharsets.UTF_8));
                    JSONArray list = new JSONArray(body.toString()).optJSONArray(1);
                    for (int i = 0; list != null && i < list.length() && i < 5; i++) {
                        String item = list.optString(i, "");
                        if (!item.isEmpty())
                            items.put(item);
                    }
                }
            } catch (Exception error) {
                Log.d(TAG, "suggestions failed: " + error);
            } finally {
                if (connection != null)
                    connection.disconnect();
            }
            dispatch("suggestions", "{\"query\":" + JSONObject.quote(text)
                    + ",\"items\":" + items + "}");
        });
    }

    /** Extra headers for main-frame loads (Jelly does the same for DNT). */
    private Map<String, String> requestHeaders() {
        if (!store.getSettingBoolean("do_not_track"))
            return null;
        Map<String, String> headers = new HashMap<>();
        headers.put("DNT", "1");
        return headers;
    }

    private String searchUrl(String query) {
        String engine = store.getSetting("search_engine");
        if ("duckduckgo".equals(engine))
            return "https://duckduckgo.com/?q=" + Uri.encode(query);
        if ("bing".equals(engine))
            return "https://www.bing.com/search?q=" + Uri.encode(query);
        return "https://www.google.com/search?q=" + Uri.encode(query);
    }

    private void runOnUi(Runnable runnable) {
        if (Looper.myLooper() == Looper.getMainLooper())
            runnable.run();
        else
            mainHandler.post(runnable);
    }

    private void runOnUiAndWait(Runnable runnable) {
        if (Looper.myLooper() == Looper.getMainLooper()) {
            runnable.run();
            return;
        }
        CountDownLatch latch = new CountDownLatch(1);
        mainHandler.post(() -> {
            try {
                runnable.run();
            } finally {
                latch.countDown();
            }
        });
        try {
            latch.await();
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
        }
    }

    static class Tab {
        final int id;
        WebView webView;
        String url = "";
        String title = "";
        boolean canGoBack;
        boolean canGoForward;
        int x = 0, y = 0, width = 720, height = 690;
        String contextLink;
        String contextImage;
        String httpFallback;
        // Connection state, as far as the WebView can report it:
        // none | secure | mixed | failed.
        volatile String security = "none";
        boolean isPrivate;
        int scrollUp;
        int scrollDown;

        Tab(int id, boolean isPrivate) {
            this.id = id;
            this.isPrivate = isPrivate;
        }
    }

    private class PageClient extends WebViewClient {
        private final Tab tab;

        PageClient(Tab tab) {
            this.tab = tab;
        }

        @Override
        public void onPageStarted(WebView view, String url, Bitmap favicon) {
            tab.url = url == null ? "" : url;
            tab.security = tab.url.startsWith("https://") ? "secure" : "none";
            dispatchTab(tab, "pageStarted", null);
        }

        @Override
        public void onPageCommitVisible(WebView view, String url) {
            tab.url = url == null ? "" : url;
            dispatchTab(tab, "pageCommitted", null);
        }

        @Override
        public void onPageFinished(WebView view, String url) {
            tab.url = url == null ? "" : url;
            tab.title = view.getTitle() == null ? "" : view.getTitle();
            tab.canGoBack = view.canGoBack();
            tab.canGoForward = view.canGoForward();
            tab.httpFallback = null;
            recordVisit(tab);
            dispatchTab(tab, "pageFinished", null);
        }

        @Override
        public WebResourceResponse shouldInterceptRequest(WebView view, WebResourceRequest request) {
            // Mixed content: an https page pulling http subresources.  The
            // WebView exposes no per-page certificate info, but every request
            // passes through here, so the scheme mismatch is observable.
            if (!request.isForMainFrame()) {
                Uri uri = request.getUrl();
                if (uri != null && "http".equals(uri.getScheme())
                        && tab.url.startsWith("https://") && !"mixed".equals(tab.security)) {
                    tab.security = "mixed";
                    dispatchTab(tab, "securityChanged", null);
                }
            }
            return null;
        }

        @Override
        public void onReceivedSslError(WebView view, SslErrorHandler handler, SslError error) {
            // Never continue past a certificate error silently: reflect it
            // and let the chrome ask the person (stock BB10 dialog).
            tab.security = "failed";
            dispatchTab(tab, "securityChanged", null);
            synchronized (pendingSsl) {
                pendingSsl.put(tab.id, handler);
            }
            dispatchTab(tab, "sslError", "\"reason\":" + JSONObject.quote(
                    error == null ? "" : sslReason(error.getPrimaryError())));
        }

        private String sslReason(int primaryError) {
            switch (primaryError) {
                case SslError.SSL_EXPIRED: return "The certificate has expired.";
                case SslError.SSL_IDMISMATCH: return "The certificate is for a different site.";
                case SslError.SSL_NOTYETVALID: return "The certificate is not yet valid.";
                case SslError.SSL_UNTRUSTED: return "The certificate is not trusted.";
                default: return "The certificate is invalid.";
            }
        }

        @Override
        public void onReceivedHttpAuthRequest(WebView view, HttpAuthHandler handler,
                String host, String realm) {
            synchronized (pendingAuth) {
                pendingAuth.put(tab.id, handler);
            }
            dispatchTab(tab, "httpAuth", "\"host\":" + JSONObject.quote(host == null ? "" : host)
                    + ",\"realm\":" + JSONObject.quote(realm == null ? "" : realm));
        }

        /** Saves http(s) loads to history, de-duplicating quick repeats. */
        private void recordVisit(Tab tab) {
            if (tab.isPrivate)
                return;
            String url = tab.url;
            if (url == null || !(url.startsWith("http://") || url.startsWith("https://")))
                return;
            long now = System.currentTimeMillis();
            if (url.equals(lastRecordedUrl) && now - lastRecordedAt < 5000)
                return;
            lastRecordedUrl = url;
            lastRecordedAt = now;
            String title = tab.title;
            storeExecutor.execute(() -> {
                if (store.getSettingBoolean("save_history"))
                    store.recordVisit(url, title);
            });
        }

        @Override
        public void doUpdateVisitedHistory(WebView view, String url, boolean isReload) {
            tab.url = url == null ? "" : url;
            tab.canGoBack = view.canGoBack();
            tab.canGoForward = view.canGoForward();
            dispatchTab(tab, "urlChanged", null);
        }

        @Override
        public void onReceivedError(WebView view, WebResourceRequest request, WebResourceError error) {
            if (!request.isForMainFrame())
                return;
            String failed = request.getUrl() == null ? "" : request.getUrl().toString();
            if (tab.httpFallback != null && failed.startsWith("https://")) {
                final String fallback = tab.httpFallback;
                tab.httpFallback = null;
                Log.d(TAG, "https failed, retrying " + fallback);
                runOnUi(() -> view.loadUrl(fallback));
                return;
            }
            dispatchTab(tab, "pageFailed", "\"message\":" + JSONObject.quote(String.valueOf(error.getDescription())));
        }
    }

    private class PageChromeClient extends WebChromeClient {
        private final Tab tab;

        PageChromeClient(Tab tab) {
            this.tab = tab;
        }

        @Override
        public void onShowCustomView(View view, CustomViewCallback callback) {
            if (activity instanceof BrochureActivity)
                ((BrochureActivity) activity).showFullscreen(view, callback);
            else
                callback.onCustomViewHidden();
        }

        @Override
        public void onHideCustomView() {
            if (activity instanceof BrochureActivity)
                ((BrochureActivity) activity).hideFullscreen();
        }

        @Override
        public boolean onShowFileChooser(WebView view, ValueCallback<Uri[]> callback,
                FileChooserParams params) {
            if (!(activity instanceof BrochureActivity))
                return false;
            ((BrochureActivity) activity).startFileChooser(
                    params.createIntent(), callback);
            return true;
        }

        @Override
        public void onGeolocationPermissionsShowPrompt(String origin,
                GeolocationPermissions.Callback callback) {
            if ("false".equals(store.getSetting("location"))) {
                callback.invoke(origin, false, false);
                return;
            }
            if (activity.checkSelfPermission(Manifest.permission.ACCESS_FINE_LOCATION)
                    == PackageManager.PERMISSION_GRANTED) {
                callback.invoke(origin, true, false);
                return;
            }
            pendingGeoOrigin = origin;
            pendingGeoCallback = callback;
            activity.requestPermissions(
                    new String[] { Manifest.permission.ACCESS_FINE_LOCATION }, GEO_REQUEST);
        }

        @Override
        public void onReceivedTitle(WebView view, String title) {
            tab.title = title == null ? "" : title;
            dispatchTab(tab, "titleChanged", null);
        }

        @Override
        public boolean onConsoleMessage(ConsoleMessage message) {
            // Blocked mixed content never reaches the network layer, but
            // Chromium always logs it; that is the remaining observable path.
            String text = message.message();
            if (text != null && text.contains("Mixed Content")
                    && tab.url.startsWith("https://") && !"mixed".equals(tab.security)) {
                tab.security = "mixed";
                dispatchTab(tab, "securityChanged", null);
            }
            return false;
        }

        @Override
        public void onProgressChanged(WebView view, int progress) {
            dispatchTab(tab, "progress", "\"progress\":" + progress);
        }

        private int registerDialog(JsResult result) {
            int handle = nextDialogId.getAndIncrement();
            synchronized (pendingDialogs) {
                pendingDialogs.put(handle, result);
            }
            return handle;
        }

        @Override
        public boolean onJsAlert(WebView view, String url, String message, JsResult result) {
            int handle = registerDialog(result);
            dispatch("dialog", "{\"type\":\"alert\",\"handle\":" + handle
                    + ",\"message\":" + JSONObject.quote(message) + "}");
            return true;
        }

        @Override
        public boolean onJsConfirm(WebView view, String url, String message, JsResult result) {
            int handle = registerDialog(result);
            dispatch("dialog", "{\"type\":\"confirm\",\"handle\":" + handle
                    + ",\"message\":" + JSONObject.quote(message) + "}");
            return true;
        }

        @Override
        public boolean onJsPrompt(WebView view, String url, String message, String defaultValue,
                                 JsPromptResult result) {
            int handle = registerDialog(result);
            dispatch("dialog", "{\"type\":\"prompt\",\"handle\":" + handle
                    + ",\"message\":" + JSONObject.quote(message)
                    + ",\"defaultValue\":" + JSONObject.quote(defaultValue) + "}");
            return true;
        }

        @Override
        public boolean onCreateWindow(WebView view, boolean isDialog, boolean isUserGesture,
                                      Message resultMsg) {
            pendingPopupUrl = "";
            dispatchTab(tab, "openWindow", "\"popup\":true");
            return false;
        }
    }
}
