package io.shizukaprotect.studio;

import android.Manifest;
import android.annotation.SuppressLint;
import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.ClipData;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.graphics.Bitmap;
import android.graphics.Insets;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.provider.Settings;
import android.util.Log;
import android.view.View;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowManager;
import android.webkit.RenderProcessGoneDetail;
import android.webkit.ValueCallback;
import android.webkit.WebChromeClient;
import android.webkit.WebResourceRequest;
import android.webkit.WebResourceResponse;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.FrameLayout;
import android.widget.Toast;
import android.window.OnBackInvokedCallback;
import android.window.OnBackInvokedDispatcher;
import java.io.File;
import org.json.JSONException;
import org.json.JSONObject;

/**
 * Single activity: an edge-to-edge WebView UI bridged to the native Lua engine.
 *
 * <p>Android conventions: edge-to-edge drawing with {@link WindowInsets}, the predictive back
 * gesture ({@link OnBackInvokedCallback}), an https asset origin ({@link AssetServer}), a WebView
 * with file access disabled, and the Storage Access Framework ({@link StorageAccess}).
 */
public final class MainActivity extends Activity {
  static final String PREFS = "shizukaprotect";
  static final String PREF_HOME = "home";
  private static final String TAG = "ShizukaProtect";
  private static final String HOME_NAME = "ShizukaProtect";
  private static final int REQUEST_FILE_CHOOSER = 40;
  private static final int REQUEST_PERMISSIONS = 43;

  private WebView web;
  private Bridge bridge;
  private StorageAccess storage;
  private AssetServer assets;
  private SharedPreferences prefs;
  private ValueCallback<Uri[]> chooser;
  private OnBackInvokedCallback backCallback;
  private JSONObject insets = new JSONObject();

  @SuppressLint({"SetJavaScriptEnabled", "AddJavascriptInterface"})
  @Override
  protected void onCreate(Bundle savedInstanceState) {
    super.onCreate(savedInstanceState);
    prefs = getSharedPreferences(PREFS, MODE_PRIVATE);
    enableEdgeToEdge(getWindow());
    WebView.setWebContentsDebuggingEnabled(BuildConfig.DEBUG);

    web = new WebView(this);
    web.setBackgroundColor(getColor(R.color.surface));
    web.setOverScrollMode(View.OVER_SCROLL_NEVER);
    configure(web.getSettings());

    assets = new AssetServer(getAssets());
    storage = new StorageAccess(this);
    bridge = new Bridge(this, web, storage, homeDir());
    web.addJavascriptInterface(bridge, Bridge.INTERFACE);
    web.setWebViewClient(new Client());
    web.setWebChromeClient(new Chrome());

    FrameLayout root = new FrameLayout(this);
    root.addView(web, new FrameLayout.LayoutParams(-1, -1));
    root.setOnApplyWindowInsetsListener(this::onInsets);
    setContentView(root);

    if (savedInstanceState == null || web.restoreState(savedInstanceState) == null) {
      web.loadUrl(AssetServer.START_URL);
    }
    registerBack();
  }

  @SuppressWarnings("deprecation")
  private static void configure(WebSettings s) {
    s.setJavaScriptEnabled(true);
    s.setDomStorageEnabled(true);
    // The UI comes from the https asset origin: no file or content access is needed.
    s.setAllowFileAccess(false);
    s.setAllowContentAccess(false);
    s.setAllowFileAccessFromFileURLs(false);
    s.setAllowUniversalAccessFromFileURLs(false);
    s.setMixedContentMode(WebSettings.MIXED_CONTENT_NEVER_ALLOW);
    s.setJavaScriptCanOpenWindowsAutomatically(false);
    s.setSupportMultipleWindows(false);
    s.setSaveFormData(false);
    s.setGeolocationEnabled(false);
    s.setTextZoom(100);
    s.setSupportZoom(false);
    s.setSafeBrowsingEnabled(true);
    s.setMediaPlaybackRequiresUserGesture(false);
  }

  @SuppressWarnings("deprecation")
  private static void enableEdgeToEdge(Window w) {
    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
      w.setDecorFitsSystemWindows(false);
    } else {
      // On API 29 and below, with adjustNothing the keyboard never shows up as an inset and content
      // stays hidden behind it. adjustResize adds the keyboard to systemWindowInsetBottom; the
      // fullscreen layout flags keep the window from shrinking, and onInsets applies the padding.
      w.setSoftInputMode(
          WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE
              | WindowManager.LayoutParams.SOFT_INPUT_STATE_UNSPECIFIED);
      w.getDecorView()
          .setSystemUiVisibility(
              View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                  | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                  | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
    }
    // At targetSdk 35+ Android 15 already draws the bars transparent and these calls are no-ops.
    // They are needed when built on-device with a lower compileSdk/targetSdk (AndroidIDE), so they
    // are called unconditionally (the VANILLA_ICE_CREAM constant does not exist at compileSdk 34).
    w.setStatusBarColor(0);
    w.setNavigationBarColor(0);
  }

  /** System bars go to the UI as CSS variables; the keyboard is applied as root padding. */
  @SuppressWarnings("deprecation")
  private WindowInsets onInsets(View root, WindowInsets in) {
    int left;
    int top;
    int right;
    int bottom;
    int ime;
    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
      Insets bars =
          in.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
      Insets kb = in.getInsets(WindowInsets.Type.ime());
      left = bars.left;
      top = bars.top;
      right = bars.right;
      bottom = bars.bottom;
      ime = kb.bottom;
    } else {
      left = in.getSystemWindowInsetLeft();
      top = in.getSystemWindowInsetTop();
      right = in.getSystemWindowInsetRight();
      bottom = in.getSystemWindowInsetBottom();
      // On API 29 and below the keyboard (with adjustResize) is added to the bottom inset. The
      // stable inset is the system bars only: a large difference means the keyboard is open.
      int stable = in.getStableInsetBottom();
      ime = bottom - stable > dp(80) ? bottom : 0;
      if (ime > 0) {
        bottom = stable;
      }
    }
    root.setPadding(0, 0, 0, ime);
    float density = getResources().getDisplayMetrics().density;
    try {
      insets =
          new JSONObject()
              .put("t", Math.round(top / density))
              .put("r", Math.round(right / density))
              .put("b", ime > 0 ? 0 : Math.round(bottom / density))
              .put("l", Math.round(left / density))
              .put("ime", ime > 0);
      bridge.pushInsets(insets);
    } catch (JSONException e) {
      Log.w(TAG, "Could not forward insets", e);
    }
    return in;
  }

  private int dp(int v) {
    return Math.round(v * getResources().getDisplayMetrics().density);
  }

  JSONObject insets() {
    return insets;
  }

  // ───────── project folder and permissions ─────────

  /** The root of shared storage; used only when broad access is granted (GitHub build). */
  @SuppressWarnings("deprecation")
  static File sharedStorageRoot() {
    return Environment.getExternalStorageDirectory();
  }

  /** The GitHub build's default project folder in shared storage. */
  static File defaultSharedHome() {
    return new File(sharedStorageRoot(), HOME_NAME);
  }

  /** Project folder: chosen › shared storage (if permitted) › app-private folder. */
  File homeDir() {
    String custom = prefs.getString(PREF_HOME, "");
    if (!custom.isEmpty()) {
      File f = new File(custom);
      if ((f.isDirectory() || f.mkdirs()) && f.canWrite()) {
        return f;
      }
    }
    File dir;
    if (hasBroadAccess()) {
      dir = defaultSharedHome();
    } else {
      File ext = getExternalFilesDir(null);
      dir = new File(ext != null ? ext : getFilesDir(), HOME_NAME);
    }
    if (!dir.isDirectory() && !dir.mkdirs()) {
      Log.w(TAG, "Could not create the project folder: " + dir);
    }
    return dir;
  }

  void saveHome(File f) {
    prefs.edit().putString(PREF_HOME, f.getAbsolutePath()).apply();
  }

  /** Broad storage access: only in the GitHub build and only once the user has granted it. */
  boolean hasBroadAccess() {
    if (!BuildConfig.ALL_FILES_ACCESS) {
      return false;
    }
    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
      return Environment.isExternalStorageManager();
    }
    return checkSelfPermission(Manifest.permission.READ_EXTERNAL_STORAGE)
            == PackageManager.PERMISSION_GRANTED
        && checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE)
            == PackageManager.PERMISSION_GRANTED;
  }

  void requestAccess() {
    if (!BuildConfig.ALL_FILES_ACCESS) {
      return;
    }
    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
      Intent app =
          new Intent(
              Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
              Uri.parse("package:" + getPackageName()));
      try {
        startActivity(app);
      } catch (ActivityNotFoundException e) {
        try {
          startActivity(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));
        } catch (ActivityNotFoundException e2) {
          Toast.makeText(this, R.string.no_settings_screen, Toast.LENGTH_LONG).show();
        }
      }
    } else {
      requestPermissions(
          new String[] {
            Manifest.permission.READ_EXTERNAL_STORAGE, Manifest.permission.WRITE_EXTERNAL_STORAGE
          },
          REQUEST_PERMISSIONS);
    }
  }

  @Override
  public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] results) {
    super.onRequestPermissionsResult(requestCode, permissions, results);
    if (requestCode == REQUEST_PERMISSIONS) {
      refresh();
    }
  }

  @Override
  protected void onResume() {
    super.onResume();
    web.onResume();
    refresh();
  }

  @Override
  protected void onPause() {
    web.onPause();
    super.onPause();
  }

  private void refresh() {
    bridge.setHome(homeDir());
    web.evaluateJavascript("window.R&&R.refreshInfo&&R.refreshInfo()", null);
  }

  // ───────── back gesture ─────────

  private void registerBack() {
    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
      backCallback = this::handleBack;
      getOnBackInvokedDispatcher()
          .registerOnBackInvokedCallback(OnBackInvokedDispatcher.PRIORITY_DEFAULT, backCallback);
    }
  }

  /** For Android 12L and below. */
  @Override
  @SuppressWarnings("deprecation")
  public void onBackPressed() {
    handleBack();
  }

  /** Back is offered to the UI first (menu, sheet, dialog); if unhandled, the app exits. */
  private void handleBack() {
    web.evaluateJavascript(
        "window.__back ? window.__back() : false",
        handled -> {
          if ("true".equals(handled)) {
            return;
          }
          finish();
        });
  }

  // ───────── activity results ─────────

  @Override
  protected void onActivityResult(int requestCode, int resultCode, Intent data) {
    if (storage.onActivityResult(requestCode, resultCode, data)) {
      return;
    }
    if (requestCode != REQUEST_FILE_CHOOSER) {
      super.onActivityResult(requestCode, resultCode, data);
      return;
    }
    if (chooser == null) {
      return;
    }
    Uri[] uris = null;
    if (resultCode == RESULT_OK && data != null) {
      ClipData clip = data.getClipData();
      if (clip != null && clip.getItemCount() > 0) {
        uris = new Uri[clip.getItemCount()];
        for (int k = 0; k < uris.length; k++) {
          uris[k] = clip.getItemAt(k).getUri();
        }
      } else if (data.getData() != null) {
        uris = new Uri[] {data.getData()};
      }
    }
    chooser.onReceiveValue(uris);
    chooser = null;
  }

  @Override
  protected void onSaveInstanceState(Bundle outState) {
    super.onSaveInstanceState(outState);
    web.saveState(outState);
  }

  @Override
  protected void onDestroy() {
    if (backCallback != null && Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
      getOnBackInvokedDispatcher().unregisterOnBackInvokedCallback(backCallback);
    }
    bridge.shutdown();
    StorageAccess.onActivityDestroyed(isFinishing());
    web.destroy();
    super.onDestroy();
  }

  // ───────── WebView clients ─────────

  private final class Client extends WebViewClient {
    @Override
    public WebResourceResponse shouldInterceptRequest(WebView view, WebResourceRequest request) {
      return assets.handle(request);
    }

    @Override
    public boolean shouldOverrideUrlLoading(WebView view, WebResourceRequest request) {
      // No navigation outside the app is allowed.
      return true;
    }

    @Override
    public void onPageStarted(WebView view, String url, Bitmap favicon) {
      bridge.setPageUrl(url);
    }

    @Override
    public void onPageFinished(WebView view, String url) {
      bridge.pushInsets(insets);
    }

    @Override
    public boolean onRenderProcessGone(WebView view, RenderProcessGoneDetail detail) {
      // The UI renderer crashed or was killed by the system: rebuild the activity.
      Log.e(TAG, "WebView renderer gone (crash: " + detail.didCrash() + ")");
      Toast.makeText(MainActivity.this, R.string.error_webview, Toast.LENGTH_SHORT).show();
      recreate();
      return true;
    }
  }

  private final class Chrome extends WebChromeClient {
    @Override
    public boolean onShowFileChooser(
        WebView view, ValueCallback<Uri[]> callback, FileChooserParams params) {
      if (chooser != null) {
        chooser.onReceiveValue(null);
      }
      chooser = callback;
      Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
      i.addCategory(Intent.CATEGORY_OPENABLE);
      i.setType("*/*");
      i.putExtra(
          Intent.EXTRA_ALLOW_MULTIPLE, params.getMode() == FileChooserParams.MODE_OPEN_MULTIPLE);
      try {
        startActivityForResult(i, REQUEST_FILE_CHOOSER);
        return true;
      } catch (ActivityNotFoundException e) {
        chooser = null;
        return false;
      }
    }
  }
}
