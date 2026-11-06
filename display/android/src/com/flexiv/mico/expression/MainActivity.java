package com.flexiv.mico.expression;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.view.View;
import android.view.WindowManager;
import android.webkit.RenderProcessGoneDetail;
import android.webkit.WebResourceRequest;
import android.webkit.WebResourceResponse;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import java.io.ByteArrayInputStream;
import java.io.IOException;
import java.io.InputStream;

/** Offline assets on a fixed local origin; no native JavaScript bridge or remote navigation. */
public final class MainActivity extends Activity {
    private static final String ORIGIN = "mico.invalid";
    private WebView view;
    private final Handler handler = new Handler(Looper.getMainLooper());
    private int rendererRestarts = 0;
    private boolean destroyed = false;
    private String endpoint = "";

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        endpoint = getPreferences(MODE_PRIVATE).getString("endpoint", "");
        configure(getIntent());
        createView();
    }
    private void configure(Intent intent) {
        if (intent.getBooleanExtra("preview", false)) {
            endpoint = "";
            getPreferences(MODE_PRIVATE).edit().putString("endpoint", endpoint).apply();
            return;
        }
        if (!intent.hasExtra("endpoint")) return;
        String value = intent.getStringExtra("endpoint");
        if (value == null) value = "";
        if (!value.isEmpty()) {
            Uri uri = Uri.parse(value);
            if (value.length() > 512 || !("ws".equals(uri.getScheme()) || "wss".equals(uri.getScheme())) ||
                uri.getHost() == null || !"/presentation".equals(uri.getPath()) || uri.getUserInfo() != null) {
                Log.e("MicoExpression", "Invalid endpoint configuration");
                return;
            }
        }
        endpoint = value;
        getPreferences(MODE_PRIVATE).edit().putString("endpoint", endpoint).apply();
    }
    private void fullscreen() {
        getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_FULLSCREEN |
            View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY |
            View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION |
            View.SYSTEM_UI_FLAG_LAYOUT_STABLE);
    }
    private WebResourceResponse asset(WebResourceRequest request) {
        Uri uri = request.getUrl();
        String path = uri.getPath();
        if (!ORIGIN.equals(uri.getHost()) || path == null || !path.startsWith("/assets/") ||
            path.contains("..") || path.substring(8).contains("/")) return emptyResponse();
        String name = path.substring(8);
        if (!name.matches("[a-z-]+\\.(html|mjs|css|json)")) return emptyResponse();
        String mime = name.endsWith(".mjs") ? "application/javascript" :
            name.endsWith(".css") ? "text/css" : name.endsWith(".json") ? "application/json" : "text/html";
        try {
            InputStream stream = getAssets().open("renderer/" + name);
            return new WebResourceResponse(mime, "UTF-8", stream);
        } catch (IOException error) { return emptyResponse(); }
    }
    private WebResourceResponse emptyResponse() {
        WebResourceResponse response = new WebResourceResponse("text/plain", "UTF-8", new ByteArrayInputStream(new byte[0]));
        response.setStatusCodeAndReasonPhrase(404, "Not Found");
        return response;
    }
    private void createView() {
        if ((getApplicationInfo().flags & android.content.pm.ApplicationInfo.FLAG_DEBUGGABLE) != 0)
            WebView.setWebContentsDebuggingEnabled(true);
        view = new WebView(this);
        view.setBackgroundColor(0xff050711);
        WebSettings settings = view.getSettings();
        settings.setJavaScriptEnabled(true);
        settings.setAllowFileAccess(false);
        settings.setAllowContentAccess(false);
        settings.setDomStorageEnabled(false);
        settings.setCacheMode(WebSettings.LOAD_NO_CACHE);
        // Only locally packaged assets are navigable; ws is for the isolated device LAN.
        settings.setMixedContentMode(WebSettings.MIXED_CONTENT_ALWAYS_ALLOW);
        view.setWebViewClient(new WebViewClient() {
            @Override public WebResourceResponse shouldInterceptRequest(WebView v, WebResourceRequest request) {
                return asset(request);
            }
            @Override public boolean shouldOverrideUrlLoading(WebView v, WebResourceRequest request) { return true; }
            @Override public boolean onRenderProcessGone(WebView v, RenderProcessGoneDetail detail) {
                Log.e("MicoExpression", "Web renderer exited");
                if (view == v) view = null;
                v.destroy();
                if (!destroyed && rendererRestarts++ < 3) handler.postDelayed(() -> {
                    if (!destroyed && view == null) createView();
                }, 2000);
                return true;
            }
        });
        setContentView(view);
        fullscreen();
        String url = "https://" + ORIGIN + "/assets/index.html";
        if (!endpoint.isEmpty()) url += "?endpoint=" + Uri.encode(endpoint);
        view.loadUrl(url);
    }
    @Override protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent); setIntent(intent); configure(intent);
        if (view != null) { view.destroy(); view = null; }
        createView();
    }
    @Override protected void onPause() {
        if (view != null) {
            view.evaluateJavascript("window.dispatchEvent(new Event('mico-pause'))", null);
            view.onPause();
        }
        super.onPause();
    }
    @Override protected void onResume() {
        super.onResume(); fullscreen();
        if (view != null) {
            view.onResume();
            view.evaluateJavascript("window.dispatchEvent(new Event('mico-resume'))", null);
        }
    }
    @Override protected void onDestroy() {
        destroyed = true; handler.removeCallbacksAndMessages(null);
        if (view != null) { view.destroy(); view = null; }
        super.onDestroy();
    }
}
