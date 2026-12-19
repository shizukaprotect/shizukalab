package io.shizukaprotect.studio;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.ClipData;
import android.content.ContentResolver;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.os.Handler;
import android.os.Looper;
import android.provider.OpenableColumns;
import android.util.Log;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.CancellationException;
import java.util.concurrent.CompletableFuture;
import java.util.concurrent.ExecutionException;

/**
 * Storage Access Framework (SAF): the file in/out path for the Google Play build.
 *
 * <p>The user picks files with the system picker; the file is copied into the project folder (the
 * engine works by file path). Outputs are saved back to a location the user chooses, again with the
 * system picker. No broad storage permission is required.
 *
 * <p>{@link #importFiles} and {@link #exportFile} are called on a background thread and block until
 * the user makes a choice.
 *
 * <p>The pending request is app-scoped (static): if the activity is recreated while the picker is
 * open, the result arrives at the new activity's {@link #onActivityResult} and still completes the
 * pending request. Previously the result would be lost, the request would block forever, and every
 * later pick would fail with "another file pick is in progress".
 */
final class StorageAccess {
  static final int REQUEST_IMPORT = 41;
  static final int REQUEST_EXPORT = 42;

  private static final String TAG = "ShizukaStorage";

  /** Reports copy progress. */
  interface Progress {
    void onProgress(String name, long done, long total);
  }

  private static final Object LOCK = new Object();
  private static CompletableFuture<Intent> pending;
  private static int pendingRequest;

  private final Activity activity;
  /** The copy survives activity recreation, so hold the application resolver. */
  private final ContentResolver resolver;
  private final Handler ui = new Handler(Looper.getMainLooper());

  StorageAccess(Activity activity) {
    this.activity = activity;
    this.resolver = activity.getApplicationContext().getContentResolver();
  }

  /** Some document providers reject the "wt" mode; fall back to "w" then. */
  private OutputStream openForWrite(Uri uri) throws IOException {
    ContentResolver cr = resolver;
    try {
      return cr.openOutputStream(uri, "wt");
    } catch (IllegalArgumentException | UnsupportedOperationException | java.io.FileNotFoundException e) {
      return cr.openOutputStream(uri, "w");
    }
  }

  /** Copies the user's chosen files under {@code dir}; returns an empty list if they cancel. */
  List<File> importFiles(File dir, boolean multiple, Progress progress)
      throws IOException, InterruptedException {
    Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
    i.addCategory(Intent.CATEGORY_OPENABLE);
    i.setType("*/*");
    i.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, multiple);
    Intent data = request(i, REQUEST_IMPORT);
    List<File> out = new ArrayList<>();
    if (data == null) {
      return out;
    }
    List<Uri> uris = new ArrayList<>();
    ClipData clip = data.getClipData();
    if (clip != null) {
      for (int k = 0; k < clip.getItemCount(); k++) {
        uris.add(clip.getItemAt(k).getUri());
      }
    } else if (data.getData() != null) {
      uris.add(data.getData());
    }
    FileApi.mkdirs(dir);
    ContentResolver cr = resolver;
    for (Uri uri : uris) {
      String name = safeName(displayName(cr, uri));
      File dst = FileApi.unique(new File(dir, name));
      long total = size(cr, uri);
      boolean done = false;
      try (InputStream in = cr.openInputStream(uri);
          OutputStream os = new FileOutputStream(dst)) {
        if (in == null) {
          throw new IOException("Could not open file: " + name);
        }
        pipe(in, os, dst.getName(), total, progress);
        done = true;
      } finally {
        if (!done && dst.exists() && !dst.delete()) {
          Log.w(TAG, "Could not delete a half-imported file: " + dst);
        }
      }
      out.add(dst);
    }
    return out;
  }

  /**
   * Turns the provider's display name into a single safe file name: "/", "\\" and ":" become
   * underscores; an empty or dot-only name becomes "file".
   */
  static String safeName(String display) {
    String n = display == null ? "" : display.replaceAll("[/\\\\:\\x00-\\x1f]", "_").trim();
    if (n.isEmpty() || n.equals(".") || n.equals("..")) {
      return "file";
    }
    return n.length() > 200 ? n.substring(n.length() - 200) : n;
  }

  /** Saves the file to a location the user chooses; returns {@code null} if they cancel. */
  Uri exportFile(File file, String mime, Progress progress)
      throws IOException, InterruptedException {
    if (!file.isFile()) {
      throw new IOException("File not found: " + file);
    }
    Intent i = new Intent(Intent.ACTION_CREATE_DOCUMENT);
    i.addCategory(Intent.CATEGORY_OPENABLE);
    i.setType(mime);
    i.putExtra(Intent.EXTRA_TITLE, file.getName());
    Intent data = request(i, REQUEST_EXPORT);
    if (data == null || data.getData() == null) {
      return null;
    }
    Uri uri = data.getData();
    try (InputStream in = new FileInputStream(file);
        OutputStream os = openForWrite(uri)) {
      if (os == null) {
        throw new IOException("Could not open the destination");
      }
      pipe(in, os, file.getName(), file.length(), progress);
    }
    return uri;
  }

  /** Called from {@link Activity#onActivityResult}. */
  boolean onActivityResult(int requestCode, int resultCode, Intent data) {
    if (requestCode != REQUEST_IMPORT && requestCode != REQUEST_EXPORT) {
      return false;
    }
    CompletableFuture<Intent> f;
    synchronized (LOCK) {
      if (pending == null || requestCode != pendingRequest) {
        return true;  // a stale pick's result: ignored
      }
      f = pending;
      pending = null;
    }
    f.complete(resultCode == Activity.RESULT_OK ? data : null);
    return true;
  }

  /**
   * Called when the activity is destroyed. If the user is leaving the app ({@code finishing}) the
   * pending pick is treated as cancelled; on recreation it is kept, since the result will arrive at
   * the new activity.
   */
  static void onActivityDestroyed(boolean finishing) {
    if (!finishing) {
      return;
    }
    CompletableFuture<Intent> f;
    synchronized (LOCK) {
      f = pending;
      pending = null;
    }
    if (f != null) {
      f.complete(null);
    }
  }

  private static void clear(CompletableFuture<Intent> f) {
    synchronized (LOCK) {
      if (pending == f) {
        pending = null;
      }
    }
  }

  private Intent request(Intent intent, int code) throws IOException, InterruptedException {
    CompletableFuture<Intent> f = new CompletableFuture<>();
    synchronized (LOCK) {
      if (pending != null) {
        throw new IOException("Another file pick is in progress.");
      }
      pending = f;
      pendingRequest = code;
    }
    ui.post(
        () -> {
          if (activity.isFinishing() || activity.isDestroyed()) {
            clear(f);
            f.completeExceptionally(new IOException("The app window closed; try again."));
            return;
          }
          try {
            activity.startActivityForResult(intent, code);
          } catch (ActivityNotFoundException e) {
            clear(f);
            f.completeExceptionally(new IOException("No file picker found", e));
          }
        });
    try {
      return f.get();
    } catch (ExecutionException e) {
      Throwable c = e.getCause();
      throw c instanceof IOException ? (IOException) c : new IOException(c);
    } catch (CancellationException e) {
      return null;
    } catch (InterruptedException e) {
      // If the pending request is not released, every later pick fails with "in progress".
      clear(f);
      throw e;
    }
  }

  private static void pipe(
      InputStream in, OutputStream out, String name, long total, Progress progress)
      throws IOException {
    byte[] buf = new byte[1 << 17];
    long done = 0;
    long lastReport = 0;
    int n;
    while ((n = in.read(buf)) > 0) {
      out.write(buf, 0, n);
      done += n;
      if (progress != null && done - lastReport >= (4L << 20)) {
        lastReport = done;
        progress.onProgress(name, done, total);
      }
    }
    if (progress != null) {
      progress.onProgress(name, done, total);
    }
  }

  private static String displayName(ContentResolver cr, Uri uri) {
    try (Cursor c =
        cr.query(uri, new String[] {OpenableColumns.DISPLAY_NAME}, null, null, null)) {
      if (c != null && c.moveToFirst() && !c.isNull(0)) {
        return c.getString(0);
      }
    } catch (RuntimeException e) {
      // Some providers do not support the query; derive the name from the URI.
    }
    String last = uri.getLastPathSegment();
    return last == null ? "file" : last;
  }

  private static long size(ContentResolver cr, Uri uri) {
    try (Cursor c = cr.query(uri, new String[] {OpenableColumns.SIZE}, null, null, null)) {
      if (c != null && c.moveToFirst() && !c.isNull(0)) {
        return c.getLong(0);
      }
    } catch (RuntimeException e) {
      // Size unknown.
    }
    return -1;
  }
}
