package io.shizukaprotect.studio;

import android.content.ActivityNotFoundException;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.os.Environment;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.webkit.JavascriptInterface;
import android.webkit.WebView;
import android.widget.Toast;
import java.io.File;
import java.io.IOException;
import java.util.Locale;
import java.util.concurrent.ConcurrentLinkedQueue;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.RejectedExecutionException;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

/**
 * Bridge between the UI (assets/ui) and the native engine.
 *
 * <p>JS side: {@code ShizukaHost.call(id, method, paramsJson)} → {@code window.__host(id, ok,
 * payload)}. A successful reply's {@code payload} is a JSON object literal (for engine JSON it is a
 * string the UI parses); an error reply's {@code payload} is a JSON-quoted message. Progress events
 * are batched via {@code window.__evts([...])}, window insets via {@code window.__insets({...})}.
 *
 * <p>Security: calls are handled only when the page was loaded from the app's own origin ({@link
 * AssetServer#ORIGIN}); the WebView cannot navigate anywhere else.
 */
final class Bridge {
  static final String INTERFACE = "ShizukaHost";
  static final String VERSION = BuildConfig.VERSION_NAME;
  private static final String TAG = "ShizukaBridge";
  private static final long EVENT_FLUSH_MS = 60;
  private static final int MAX_QUEUED_EVENTS = 5000;

  /** Engine JSON text that is not re-parsed in Java. */
  static final class RawJson {
    final String json;

    RawJson(String json) {
      this.json = json;
    }

    @Override
    public String toString() {
      return json;
    }
  }

  private final MainActivity activity;
  private final WebView web;
  private final StorageAccess storage;
  private final Inspector inspector = new Inspector();
  private final ExecutorService pool = Executors.newCachedThreadPool();
  // Inspection is a single stateful session: every ida call is serialized onto one thread.
  private final ExecutorService idaQueue = Executors.newSingleThreadExecutor();
  private final Handler ui = new Handler(Looper.getMainLooper());
  private final ConcurrentLinkedQueue<String> events = new ConcurrentLinkedQueue<>();
  private volatile File home;
  private volatile boolean trusted;
  /** The page made at least one bridge call: its event handlers are installed. */
  private volatile boolean pageReady;
  private volatile boolean destroyed;
  private boolean flushScheduled;

  Bridge(MainActivity activity, WebView web, StorageAccess storage, File home) {
    this.activity = activity;
    this.web = web;
    this.storage = storage;
    this.home = home;
  }

  File home() {
    return home;
  }

  /** Reports the loaded page's origin; only our own origin is trusted. */
  void setPageUrl(String url) {
    trusted = url != null && AssetServer.isOwn(Uri.parse(url));
    pageReady = false;
  }

  void setHome(File newHome) {
    if (newHome != null && !newHome.equals(home)) {
      File old = home;
      home = newHome;
      // Drop any open inspection session tied to the previous project folder.
      idaQueue.execute(() -> inspector.close(old.getAbsolutePath()));
    }
  }

  /**
   * Called when the activity is destroyed. The executor pool is shut down without force so an
   * open file-picker result arriving at the new activity can still complete its copy (its reply is
   * ignored).
   */
  void shutdown() {
    destroyed = true;
    pool.shutdown();
    idaQueue.shutdownNow();
  }

  /** Forwards window insets (CSS pixels) to the UI. */
  void pushInsets(JSONObject insets) {
    js("window.__insets&&window.__insets(" + insets + ")");
  }

  /** Main thread only. */
  private void js(String script) {
    if (destroyed) {
      return;
    }
    web.evaluateJavascript(script, null);
  }

  // ───────── JS entry ─────────

  @JavascriptInterface
  public void call(int id, String method, String json) {
    if (!trusted || destroyed) {
      Log.w(TAG, "Rejected bridge call from an untrusted origin or a closed page: " + method);
      return;
    }
    pageReady = true;
    ExecutorService ex = "ida".equals(method) ? idaQueue : pool;
    try {
      ex.execute(() -> respond(id, method, json));
    } catch (RejectedExecutionException e) {
      // The activity is shutting down.
    }
  }

  private void respond(int id, String method, String json) {
    String payload;
    boolean ok;
    boolean literal = false;
    try {
      JSONObject p = json == null || json.isEmpty() ? new JSONObject() : new JSONObject(json);
      Object r = dispatch(method, p);
      if (r == null) {
        payload = "{}";
        literal = true;
      } else if (r instanceof JSONObject || r instanceof JSONArray) {
        // org.json output is valid JSON = a valid JS expression: hand it over as an object literal.
        payload = r.toString();
        literal = true;
      } else {
        // Engine JSON not parsed in Java: JS does JSON.parse (kept as text if malformed).
        payload = r.toString();
      }
      ok = true;
    } catch (InterruptedException e) {
      Thread.currentThread().interrupt();
      payload = JSONObject.quote("Interrupted");
      ok = false;
    } catch (OutOfMemoryError e) {
      payload = JSONObject.quote("Out of memory: the file is too large for this device.");
      ok = false;
    } catch (Throwable e) {
      // Errors too (e.g. a native library that failed to load: UnsatisfiedLinkError) are caught;
      // otherwise the app would crash and the JS request would hang forever.
      String m = e.getMessage();
      payload = JSONObject.quote(m == null || m.isEmpty() ? e.toString() : m);
      ok = false;
    }
    if (destroyed) {
      return;
    }
    String script;
    try {
      String arg = literal ? payload : JSONObject.quote(payload);
      payload = null;
      script = "window.__host(" + id + "," + ok + "," + jsSafe(arg) + ")";
    } catch (OutOfMemoryError e) {
      script =
          "window.__host(" + id + ",false,"
              + JSONObject.quote(JSONObject.quote("Out of memory: the result could not be delivered."))
              + ")";
    }
    final String s = script;
    ui.post(() -> js(s));
  }

  /**
   * U+2028/U+2029 are valid in JSON but are syntax errors inside a string in pre-ES2019 JS (on old
   * WebViews the reply never arrives). In JSON text they can only occur inside a string, so escaping
   * them does not change the meaning.
   */
  static String jsSafe(String s) {
    if (s.indexOf('\u2028') < 0 && s.indexOf('\u2029') < 0) {
      return s;
    }
    return s.replace("\u2028", "\\u2028").replace("\u2029", "\\u2029");
  }

  private Object dispatch(String method, JSONObject p) throws Exception {
    switch (method) {
      case "info":
        return info();
      case "setHome":
        return setHomeFromUi(p.getString("path"));
      case "requestAccess":
        ui.post(activity::requestAccess);
        return new JSONObject();
      case "fs.roots":
        return roots();
      case "fs.list":
        return FileApi.list(
            p.optString("path", "").isEmpty() ? home : new File(p.getString("path")),
            activity.hasBroadAccess());
      case "fs.read":
        return FileApi.read(new File(p.getString("path")), p.optInt("max", 2 << 20));
      case "fs.write":
        return FileApi.write(
            new File(p.getString("path")),
            p.getString("text"),
            p.optBoolean("backup", false) ? new File(home, "backup") : null);
      case "fs.exists": {
        File f = new File(p.getString("path"));
        return new JSONObject().put("exists", f.exists()).put("dir", f.isDirectory());
      }
      case "ida":
        return inspector.call(new JSONObject(p.toString()), home.getAbsolutePath());
      case "lua":
        return LuaLab.run(p, new File(home, "lualab"));
      case "saf.import":
        return safImport(p.optBoolean("multiple", false));
      case "saf.export":
        return safExport(new File(p.getString("path")));
      case "copy":
        copy(p.optString("text"));
        return new JSONObject();
      case "share":
        share(p);
        return new JSONObject();
      case "reveal":
        reveal(p);
        return new JSONObject();
      case "quit":
        ui.post(activity::finishAndRemoveTask);
        return new JSONObject();
      default:
        throw new IOException("Unknown method: " + method);
    }
  }

  // ───────── info ─────────

  private JSONObject info() throws JSONException {
    JSONObject lua = LuaLab.status();
    return new JSONObject()
        .put("app", activity.getString(R.string.app_name))
        .put("version", VERSION)
        .put("platform", "android")
        .put("flavor", BuildConfig.FLAVOR)
        .put("allFilesAccess", BuildConfig.ALL_FILES_ACCESS)
        .put("sdk", Build.VERSION.SDK_INT)
        .put("home", home.getAbsolutePath())
        .put("access", activity.hasBroadAccess())
        .put("insets", activity.insets())
        .put("lua", lua == null ? JSONObject.NULL : lua);
  }

  private JSONObject setHomeFromUi(String path) throws IOException, JSONException {
    File f = new File(path);
    FileApi.mkdirs(f);
    if (!f.canWrite()) {
      throw new IOException("This folder cannot be written to: " + path);
    }
    activity.saveHome(f);
    setHome(f);
    return new JSONObject().put("home", f.getAbsolutePath());
  }

  private JSONObject roots() throws JSONException {
    JSONArray a = new JSONArray();
    root(a, "Project", home, "home");
    root(a, "Imports", new File(home, "import"), "download");
    if (activity.hasBroadAccess()) {
      File ext = MainActivity.sharedStorageRoot();
      root(a, "Downloads", new File(ext, Environment.DIRECTORY_DOWNLOADS), "download");
      root(a, "Internal storage", ext, "phone");
    }
    File app = activity.getExternalFilesDir(null);
    if (app != null && !isUnder(home, app)) {
      root(a, "App", app, "drive");
    }
    return new JSONObject().put("roots", a);
  }

  private static boolean isUnder(File f, File dir) {
    String p = f.getAbsolutePath();
    String d = dir.getAbsolutePath();
    return p.equals(d) || p.startsWith(d + File.separator);
  }

  private static void root(JSONArray a, String label, File f, String icon) throws JSONException {
    if (f != null && f.isDirectory()) {
      a.put(
          new JSONObject()
              .put("label", label)
              .put("path", f.getAbsolutePath())
              .put("icon", icon));
    }
  }

  /** Batches events every {@value #EVENT_FLUSH_MS} ms so the UI does not stall on bursts. */
  private void emit(String json) {
    if (destroyed) {
      return;
    }
    events.add(json);
    synchronized (this) {
      if (flushScheduled) {
        return;
      }
      flushScheduled = true;
    }
    ui.postDelayed(this::flush, EVENT_FLUSH_MS);
  }

  private void flush() {
    synchronized (this) {
      flushScheduled = false;
    }
    if (!pageReady) {
      while (events.size() > MAX_QUEUED_EVENTS) {
        events.poll();
      }
      if (!events.isEmpty() && !destroyed) {
        synchronized (this) {
          flushScheduled = true;
        }
        ui.postDelayed(this::flush, 250);
      }
      return;
    }
    StringBuilder b = new StringBuilder("[");
    int n = 0;
    String s;
    while ((s = events.poll()) != null) {
      if (n++ > 0) {
        b.append(',');
      }
      b.append(s);
    }
    if (n == 0) {
      return;
    }
    b.append(']');
    js("window.__evts&&window.__evts(" + jsSafe(b.toString()) + ")");
  }

  // ───────── Storage Access Framework ─────────

  private JSONObject safImport(boolean multiple)
      throws IOException, InterruptedException, JSONException {
    java.util.List<File> files =
        storage.importFiles(new File(home, "import"), multiple, this::copyProgress);
    JSONArray paths = new JSONArray();
    for (File f : files) {
      paths.put(f.getAbsolutePath());
    }
    return new JSONObject().put("paths", paths);
  }

  private JSONObject safExport(File file) throws IOException, InterruptedException, JSONException {
    Uri uri = storage.exportFile(file, FileProvider.mimeOf(file.getName()), this::copyProgress);
    return new JSONObject().put("saved", uri != null).put("uri", uri == null ? "" : uri.toString());
  }

  private void copyProgress(String name, long done, long total) {
    try {
      emit(
          new JSONObject()
              .put("type", "copy")
              .put("name", name)
              .put("done", done)
              .put("total", total)
              .toString());
    } catch (JSONException e) {
      Log.w(TAG, "Could not build a progress event", e);
    }
  }

  // ───────── clipboard, share, reveal ─────────

  private void copy(String text) {
    ui.post(
        () -> {
          ClipboardManager cm =
              (ClipboardManager) activity.getSystemService(Context.CLIPBOARD_SERVICE);
          if (cm != null) {
            cm.setPrimaryClip(ClipData.newPlainText(activity.getString(R.string.app_name), text));
          }
        });
  }

  /** {@code share}: a local file ({@code path}) via FileProvider, or a link ({@code url}) as text. */
  private void share(JSONObject p) throws IOException, JSONException {
    if (p.has("url") && !p.isNull("url")) {
      shareText(p.getString("url"));
      return;
    }
    shareFile(new File(p.getString("path")));
  }

  private void shareText(String text) {
    ui.post(
        () -> {
          if (destroyed) {
            return;
          }
          Intent send = new Intent(Intent.ACTION_SEND);
          send.setType("text/plain");
          send.putExtra(Intent.EXTRA_TEXT, text);
          try {
            activity.startActivity(Intent.createChooser(send, text));
          } catch (ActivityNotFoundException e) {
            Toast.makeText(activity, R.string.no_share_app, Toast.LENGTH_SHORT).show();
          }
        });
  }

  private void shareFile(File file) throws IOException {
    if (!file.isFile()) {
      throw new IOException("File not found: " + file);
    }
    // FileProvider serves only the app's own roots and the project folder. A file elsewhere
    // (e.g. Downloads) is copied into the app's share folder first, or the receiver cannot open it.
    final File f = underAppRoots(file) ? file : copyForShare(file);
    Uri uri = FileProvider.uriFor(activity, f);
    ui.post(
        () -> {
          if (destroyed) {
            return;
          }
          Intent send = new Intent(Intent.ACTION_SEND);
          send.setType(FileProvider.mimeOf(f.getName()));
          send.putExtra(Intent.EXTRA_STREAM, uri);
          send.putExtra(Intent.EXTRA_TITLE, f.getName());
          send.setClipData(ClipData.newRawUri(f.getName(), uri));
          // Read permission only, and only for this URI; no write, no persistable grant.
          send.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
          try {
            activity.startActivity(Intent.createChooser(send, f.getName()));
          } catch (ActivityNotFoundException e) {
            Toast.makeText(activity, R.string.no_share_app, Toast.LENGTH_SHORT).show();
          }
        });
  }

  /** {@code reveal}: open a {@code url} in an external app, or view a local file ({@code path}). */
  private void reveal(JSONObject p) throws IOException, JSONException {
    if (p.has("url") && !p.isNull("url")) {
      openUrl(p.getString("url"));
      return;
    }
    revealFile(new File(p.getString("path")));
  }

  private void openUrl(String url) throws IOException {
    Uri uri = Uri.parse(url);
    String scheme = uri.getScheme();
    scheme = scheme == null ? "" : scheme.toLowerCase(Locale.ROOT);
    // Only hand well-known web/mail links to other apps; never arbitrary intent schemes.
    if (!scheme.equals("https") && !scheme.equals("http") && !scheme.equals("mailto")) {
      throw new IOException("Unsupported link: " + url);
    }
    ui.post(
        () -> {
          if (destroyed) {
            return;
          }
          Intent view = new Intent(Intent.ACTION_VIEW, uri);
          try {
            activity.startActivity(view);
          } catch (ActivityNotFoundException e) {
            Toast.makeText(activity, R.string.no_open_app, Toast.LENGTH_SHORT).show();
          }
        });
  }

  private void revealFile(File file) throws IOException {
    if (!file.isFile()) {
      throw new IOException("File not found: " + file);
    }
    final File f = underAppRoots(file) ? file : copyForShare(file);
    Uri uri = FileProvider.uriFor(activity, f);
    ui.post(
        () -> {
          if (destroyed) {
            return;
          }
          Intent view = new Intent(Intent.ACTION_VIEW);
          view.setDataAndType(uri, FileProvider.mimeOf(f.getName()));
          view.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
          try {
            activity.startActivity(Intent.createChooser(view, f.getName()));
          } catch (ActivityNotFoundException e) {
            Toast.makeText(activity, R.string.no_open_app, Toast.LENGTH_SHORT).show();
          }
        });
  }

  private boolean underAppRoots(File f) throws IOException {
    String path = f.getCanonicalPath();
    File ext = activity.getExternalFilesDir(null);
    File[] roots = {activity.getFilesDir(), ext, home};
    for (File r : roots) {
      if (r != null && path.startsWith(r.getCanonicalPath() + File.separator)) {
        return true;
      }
    }
    return false;
  }

  private File copyForShare(File src) throws IOException {
    File ext = activity.getExternalFilesDir(null);
    File dir = new File(ext != null ? ext : activity.getFilesDir(), "share");
    File[] old = dir.listFiles();
    if (old != null) {
      for (File o : old) {
        if (!o.delete()) {
          Log.w(TAG, "Could not delete an old shared file: " + o);
        }
      }
    }
    FileApi.mkdirs(dir);
    File dst = new File(dir, src.getName());
    FileApi.copy(src, dst);
    return dst;
  }
}
