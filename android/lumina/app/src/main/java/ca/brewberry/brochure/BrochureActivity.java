package ca.brewberry.brochure;

import android.annotation.SuppressLint;
import android.app.Activity;
import android.content.Intent;
import android.graphics.Color;
import android.os.Bundle;
import android.util.Log;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.hardware.input.InputManager;
import android.os.SystemClock;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.widget.ImageView;
import android.webkit.ConsoleMessage;
import android.webkit.WebChromeClient;
import android.webkit.WebResourceRequest;
import android.webkit.WebResourceResponse;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.FrameLayout;

import android.net.Uri;
import android.webkit.ValueCallback;

import java.io.ByteArrayInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.util.HashMap;
import java.util.Map;

/**
 * Brochure: a BlackBerry 10 style browser chrome on Android using the system WebView.
 *
 * The chrome is a WebView running the stock BB10 HTML/CSS with Brochure's own
 * JavaScript (brochure.js).  Page tabs are separate WebViews below it.
 */
public class BrochureActivity extends Activity {

    static final String ORIGIN = "https://brochure.brewberry.ca";
    static final String CHROME_URL = ORIGIN + "/chrome/index.html";
    static final String ACTION_OPEN_URL = "ca.brewberry.brochure.OPEN_URL";
    static final String EXTRA_URL = "url";

    private FrameLayout root;
    private FrameLayout pageContainer;
    private WebView chromeView;
    private BrochureBridge bridge;
    // Virtual pointer for the trackpad (stock Classic browser behaviour).
    private View cursorView;
    private boolean cursorMode;
    private boolean cursorVisible;
    private float cursorX;
    private float cursorY;
    private int cursorStep;
    private long lastCursorMove;

    private View customView;
    private WebChromeClient.CustomViewCallback customViewCallback;
    private ValueCallback<Uri[]> fileChooserCallback;
    private static final int FILE_CHOOSER_REQUEST = 1;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        setContentView(R.layout.activity_main);

        root = findViewById(R.id.root);
        pageContainer = findViewById(R.id.page_container);
        chromeView = findViewById(R.id.chrome);
        hideSystemBars();

        bridge = new BrochureBridge(this, chromeView, pageContainer);
        bridge.setPendingUrl(shortcutUrl(getIntent()));

        configureChrome(chromeView);
        chromeView.addJavascriptInterface(bridge, "Brochure");
        chromeView.loadUrl(CHROME_URL);

        cursorMode = hasTrackball();
        if (cursorMode)
            createCursor();
    }

    /** True when a trackball-style device exists (the Classic's trackpad). */
    private boolean hasTrackball() {
        InputManager manager = (InputManager) getSystemService(INPUT_SERVICE);
        for (int id : manager.getInputDeviceIds()) {
            InputDevice device = manager.getInputDevice(id);
            if (device != null
                    && (device.getSources() & InputDevice.SOURCE_TRACKBALL) == InputDevice.SOURCE_TRACKBALL)
                return true;
        }
        return false;
    }

    private void createCursor() {
        int size = Math.max(24,
                Math.round(getResources().getDisplayMetrics().widthPixels * 0.045f));
        ImageView view = new ImageView(this);
        view.setImageBitmap(cursorBitmap(size));
        view.setLayoutParams(new FrameLayout.LayoutParams(size, size));
        view.setVisibility(View.GONE);
        root.addView(view);
        cursorView = view;
        cursorX = getResources().getDisplayMetrics().widthPixels / 2f;
        cursorY = getResources().getDisplayMetrics().heightPixels / 2f;
    }

    /** The BB10-style arrow: white fill, dark outline. */
    private static Bitmap cursorBitmap(int size) {
        Bitmap bitmap = Bitmap.createBitmap(size, size, Bitmap.Config.ARGB_8888);
        Canvas canvas = new Canvas(bitmap);
        float scale = size / 24f;
        Path path = new Path();
        path.moveTo(2 * scale, 1 * scale);
        path.lineTo(2 * scale, 17 * scale);
        path.lineTo(6 * scale, 13 * scale);
        path.lineTo(9 * scale, 20 * scale);
        path.lineTo(12 * scale, 19 * scale);
        path.lineTo(9 * scale, 12 * scale);
        path.lineTo(14 * scale, 12 * scale);
        path.close();
        Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
        fill.setColor(Color.WHITE);
        canvas.drawPath(path, fill);
        Paint stroke = new Paint(Paint.ANTI_ALIAS_FLAG);
        stroke.setStyle(Paint.Style.STROKE);
        stroke.setStrokeWidth(Math.max(1, scale));
        stroke.setColor(Color.BLACK);
        canvas.drawPath(path, stroke);
        return bitmap;
    }

    private void showCursor(float x, float y) {
        cursorX = Math.max(0, Math.min(root.getWidth() - 1, x));
        cursorY = Math.max(0, Math.min(root.getHeight() - 1, y));
        cursorView.setX(cursorX);
        cursorView.setY(cursorY);
        cursorView.setVisibility(View.VISIBLE);
        // bringToFront() on the WebViews must never bury the pointer.
        cursorView.bringToFront();
        cursorVisible = true;
    }

    private void hideCursor() {
        if (!cursorVisible)
            return;
        cursorVisible = false;
        cursorView.setVisibility(View.GONE);
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        if (handleCursorKey(event))
            return true;
        return super.dispatchKeyEvent(event);
    }

    /**
     * Trackpad as pointer: DPAD steps move the cursor, DPAD_CENTER clicks
     * (the trackpad press arrives as DPAD_CENTER from the keypad matrix).
     * Disabled while the address field has focus so arrows keep editing text.
     */
    private boolean handleCursorKey(KeyEvent event) {
        if (!cursorMode || bridge == null || bridge.isUrlFieldFocused())
            return false;
        int code = event.getKeyCode();
        if (code == KeyEvent.KEYCODE_DPAD_CENTER) {
            if (event.getAction() == KeyEvent.ACTION_DOWN) {
                if (!cursorVisible)
                    showCursor(cursorX, cursorY);
                bridge.clickAt(cursorX, cursorY);
            }
            return true;
        }
        boolean direction = code == KeyEvent.KEYCODE_DPAD_UP || code == KeyEvent.KEYCODE_DPAD_DOWN
                || code == KeyEvent.KEYCODE_DPAD_LEFT || code == KeyEvent.KEYCODE_DPAD_RIGHT;
        if (!direction)
            return false;
        if (event.getAction() != KeyEvent.ACTION_DOWN)
            return true;
        long now = SystemClock.uptimeMillis();
        int base = Math.max(8, Math.round(root.getWidth() * 0.017f));
        if (now - lastCursorMove > 300)
            cursorStep = base;
        else
            cursorStep = Math.min(cursorStep + 2, base * 3);
        lastCursorMove = now;
        float x = cursorX;
        float y = cursorY;
        if (code == KeyEvent.KEYCODE_DPAD_LEFT)
            x -= cursorStep;
        else if (code == KeyEvent.KEYCODE_DPAD_RIGHT)
            x += cursorStep;
        else if (code == KeyEvent.KEYCODE_DPAD_UP)
            y -= cursorStep;
        else
            y += cursorStep;
        showCursor(x, y);
        bridge.hoverAt(cursorX, cursorY);
        return true;
    }

    @Override
    public boolean dispatchTouchEvent(MotionEvent event) {
        // Like the stock browser, a finger on the screen takes over from the
        // pointer.
        if (event.getSource() == InputDevice.SOURCE_TOUCHSCREEN)
            hideCursor();
        return super.dispatchTouchEvent(event);
    }

    @Override
    protected void onPause() {
        super.onPause();
        if (cursorMode)
            hideCursor();
    }

    @Override
    public void onBackPressed() {
        // A fullscreen video is dismissed first.
        if (customView != null) {
            hideFullscreen();
            return;
        }
        // Let the chrome unwind its own state first (menus, screens, dialogs,
        // editing), then go back in the page, and only then leave the app.
        chromeView.evaluateJavascript(
                "(window.brochureBack && window.brochureBack()) ? true : false",
                value -> {
                    if ("true".equals(value))
                        return;
                    if (bridge.goBackInActivePage())
                        return;
                    leaveApp();
                });
    }

    /** Plays a video in the WebView's fullscreen custom view. */
    void showFullscreen(View view, WebChromeClient.CustomViewCallback callback) {
        if (customView != null) {
            callback.onCustomViewHidden();
            return;
        }
        customView = view;
        customViewCallback = callback;
        root.addView(view, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));
        chromeView.setVisibility(View.GONE);
        pageContainer.setVisibility(View.GONE);
        hideSystemBars();
    }

    void hideFullscreen() {
        if (customView == null)
            return;
        root.removeView(customView);
        chromeView.setVisibility(View.VISIBLE);
        pageContainer.setVisibility(View.VISIBLE);
        if (customViewCallback != null)
            customViewCallback.onCustomViewHidden();
        customView = null;
        customViewCallback = null;
    }

    /** Opens the system file picker for an <input type=file>. */
    void startFileChooser(Intent intent, ValueCallback<Uri[]> callback) {
        if (fileChooserCallback != null)
            fileChooserCallback.onReceiveValue(null);
        fileChooserCallback = callback;
        try {
            startActivityForResult(intent, FILE_CHOOSER_REQUEST);
        } catch (Exception error) {
            fileChooserCallback = null;
            callback.onReceiveValue(null);
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        if (requestCode == FILE_CHOOSER_REQUEST) {
            ValueCallback<Uri[]> callback = fileChooserCallback;
            fileChooserCallback = null;
            if (callback != null)
                callback.onReceiveValue(
                        WebChromeClient.FileChooserParams.parseResult(resultCode, data));
            return;
        }
        super.onActivityResult(requestCode, resultCode, data);
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
        bridge.onPermissionsResult(requestCode, grantResults);
    }

    @Override
    protected void onStop() {
        super.onStop();
        android.webkit.CookieManager.getInstance().flush();
    }

    private void leaveApp() {
        super.onBackPressed();
    }

    private static String shortcutUrl(Intent intent) {
        if (intent == null || !ACTION_OPEN_URL.equals(intent.getAction()))
            return null;
        return intent.getStringExtra(EXTRA_URL);
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        String url = shortcutUrl(intent);
        if (url != null)
            chromeView.evaluateJavascript(
                    "window.brochureOpenUrl && window.brochureOpenUrl("
                            + org.json.JSONObject.quote(url) + ");", null);
    }

    private void hideSystemBars() {
        getWindow().getDecorView().setSystemUiVisibility(
                View.SYSTEM_UI_FLAG_FULLSCREEN
                        | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                        | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                        | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                        | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                        | View.SYSTEM_UI_FLAG_LAYOUT_STABLE);
    }

    @SuppressLint("SetJavaScriptEnabled")
    private void configureChrome(WebView view) {
        view.setBackgroundColor(Color.TRANSPARENT);
        WebSettings settings = view.getSettings();
        settings.setJavaScriptEnabled(true);
        settings.setDomStorageEnabled(true);
        settings.setDatabaseEnabled(true);
        settings.setAllowFileAccess(true);
        settings.setAllowContentAccess(true);
        settings.setSupportZoom(false);
        settings.setBuiltInZoomControls(false);
        settings.setDisplayZoomControls(false);
        settings.setMediaPlaybackRequiresUserGesture(true);
        // The chrome is authored for 720 design units on a 720x720 panel.
        settings.setUseWideViewPort(true);
        settings.setLoadWithOverviewMode(false);
        view.setWebViewClient(new AssetClient());
        view.setWebChromeClient(new ChromeConsoleClient());
    }

    FrameLayout getPageContainer() {
        return pageContainer;
    }

    /**
     * Serve the chrome's local files from app assets under a real HTTPS origin so
     * localStorage and XHR behave like a normal web page.
     */
    static class AssetClient extends WebViewClient {
        private final Map<String, String> mimeTypes = new HashMap<>();

        AssetClient() {
            mimeTypes.put("html", "text/html");
            mimeTypes.put("js", "application/javascript");
            mimeTypes.put("css", "text/css");
            mimeTypes.put("json", "application/json");
            mimeTypes.put("png", "image/png");
            mimeTypes.put("jpg", "image/jpeg");
            mimeTypes.put("jpeg", "image/jpeg");
            mimeTypes.put("gif", "image/gif");
            mimeTypes.put("svg", "image/svg+xml");
            mimeTypes.put("woff", "font/woff");
            mimeTypes.put("ttf", "font/ttf");
            mimeTypes.put("xml", "application/xml");
        }

        private WebResourceResponse serveIndex(WebView view, int width) {
            try {
                java.io.InputStream in = view.getContext().getAssets().open("chrome/index.html");
                byte[] raw = readAll(in);
                String html = new String(raw, "UTF-8").replace("width=720", "width=" + width);
                // BB10 ships one design-unit stylesheet per device class; pick
                // the one matching this screen's resolution.
                String designUnit = "design-unit-8.css";
                if (width >= 1080)
                    designUnit = "design-unit-12.css";
                else if (width >= 768)
                    designUnit = "design-unit-10.css";
                html = html.replace("styles/design-unit-8.css", "styles/" + designUnit);
                Log.d("BrochureAsset", "200 index.html width=" + width + " " + designUnit);
                Map<String, String> headers = new HashMap<>();
                headers.put("Cache-Control", "no-store");
                return new WebResourceResponse("text/html", "utf-8", 200, "OK",
                        headers, new ByteArrayInputStream(html.getBytes("UTF-8")));
            } catch (IOException e) {
                return new WebResourceResponse("text/plain", "utf-8", 404, "Not Found",
                        new HashMap<>(), new ByteArrayInputStream(new byte[0]));
            }
        }

        private byte[] readAll(java.io.InputStream in) throws IOException {
            java.io.ByteArrayOutputStream out = new java.io.ByteArrayOutputStream();
            byte[] buffer = new byte[8192];
            int read;
            while ((read = in.read(buffer)) != -1)
                out.write(buffer, 0, read);
            in.close();
            return out.toByteArray();
        }

        @Override
        public WebResourceResponse shouldInterceptRequest(WebView view, WebResourceRequest request) {
            String url = request.getUrl().toString();
            // Only the chrome's own origin is served; everything else is a real
            // network request (the chrome itself never navigates away).
            if (!url.startsWith(ORIGIN + "/"))
                return null;
            String path = url.substring(ORIGIN.length() + 1);
            int query = path.indexOf('?');
            if (query >= 0)
                path = path.substring(0, query);
            int hash = path.indexOf('#');
            if (hash >= 0)
                path = path.substring(0, hash);
            if ("chrome/index.html".equals(path)) {
                // The stock chrome is authored per physical resolution
                // (design units == physical pixels), so the viewport width is
                // this screen's pixel width, like BB10 on each device.
                int width = view.getWidth();
                if (width <= 0)
                    width = view.getContext().getResources().getDisplayMetrics().widthPixels;
                return serveIndex(view, width);
            }
            InputStream stream;
            try {
                stream = view.getContext().getAssets().open(path);
                Log.d("BrochureAsset", "200 " + path);
            } catch (IOException e) {
                Log.d("BrochureAsset", "404 " + path);
                return new WebResourceResponse("text/plain", "utf-8", 404, "Not Found",
                        new HashMap<>(), new ByteArrayInputStream(new byte[0]));
            }
            // WebView owns and closes the stream; do not close it here.
            String extension = "";
            int dot = path.lastIndexOf('.');
            if (dot >= 0)
                extension = path.substring(dot + 1).toLowerCase();
            String mime = mimeTypes.getOrDefault(extension, "application/octet-stream");
            Map<String, String> headers = new HashMap<>();
            headers.put("Access-Control-Allow-Origin", "*");
            headers.put("Cache-Control", "no-store");
            return new WebResourceResponse(mime, "utf-8", 200, "OK", headers, stream);
        }
    }

    static class ChromeConsoleClient extends WebChromeClient {
        @Override
        public boolean onConsoleMessage(ConsoleMessage message) {
            Log.d("BrochureChrome", message.message() + " @"
                    + message.sourceId() + ":" + message.lineNumber());
            return true;
        }
    }
}
