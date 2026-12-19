package io.shizukaprotect.studio;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.content.Context;
import android.database.Cursor;
import android.database.MatrixCursor;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.provider.OpenableColumns;
import java.io.File;
import java.io.FileNotFoundException;
import java.io.IOException;
import java.util.Locale;

/**
 * Read-only content provider for sharing.
 *
 * <p>Not exported ({@code exported=false}); only URIs granted individually with {@code
 * FLAG_GRANT_READ_URI_PERMISSION} can be read, and only files under the app's permitted roots are
 * served (verified against each root's canonical path).
 */
public final class FileProvider extends ContentProvider {

  static String authority(Context c) {
    return c.getPackageName() + ".files";
  }

  static Uri uriFor(Context c, File f) {
    return new Uri.Builder()
        .scheme("content")
        .authority(authority(c))
        .encodedPath(Uri.encode(f.getAbsolutePath(), "/"))
        .build();
  }

  static String mimeOf(String name) {
    String n = name.toLowerCase(Locale.ROOT);
    if (n.endsWith(".json")) {
      return "application/json";
    }
    if (n.endsWith(".lua") || n.endsWith(".txt") || n.endsWith(".log")) {
      return "text/plain";
    }
    if (n.endsWith(".zip")) {
      return "application/zip";
    }
    return "application/octet-stream";
  }

  private File file(Uri uri) throws FileNotFoundException {
    String p = uri.getPath();
    if (p == null) {
      throw new FileNotFoundException();
    }
    File f;
    try {
      f = new File(p).getCanonicalFile();
    } catch (IOException e) {
      throw new FileNotFoundException(p);
    }
    if (!f.isFile() || !isAllowed(f)) {
      throw new FileNotFoundException(p);
    }
    return f;
  }

  /** Only the app's own folders and the user's chosen project folder. */
  private boolean isAllowed(File f) {
    Context c = getContext();
    if (c == null) {
      return false;
    }
    String path = f.getPath();
    String home =
        c.getSharedPreferences(MainActivity.PREFS, Context.MODE_PRIVATE)
            .getString(MainActivity.PREF_HOME, "");
    File[] roots = {
      c.getFilesDir(),
      c.getExternalFilesDir(null),
      home.isEmpty() ? null : new File(home),
      BuildConfig.ALL_FILES_ACCESS ? MainActivity.defaultSharedHome() : null
    };
    for (File root : roots) {
      if (root != null) {
        try {
          String r = root.getCanonicalPath();
          if (path.startsWith(r + File.separator)) {
            return true;
          }
        } catch (IOException e) {
          // Skip this root.
        }
      }
    }
    return false;
  }

  @Override
  public boolean onCreate() {
    return true;
  }

  @Override
  public ParcelFileDescriptor openFile(Uri uri, String mode) throws FileNotFoundException {
    if (mode != null && mode.contains("w")) {
      throw new FileNotFoundException("Read-only");
    }
    return ParcelFileDescriptor.open(file(uri), ParcelFileDescriptor.MODE_READ_ONLY);
  }

  @Override
  public String getType(Uri uri) {
    String p = uri.getPath();
    return mimeOf(p == null ? "" : p);
  }

  @Override
  public Cursor query(
      Uri uri, String[] projection, String selection, String[] selectionArgs, String sortOrder) {
    File f;
    try {
      f = file(uri);
    } catch (FileNotFoundException e) {
      return null;
    }
    String[] cols =
        projection != null
            ? projection
            : new String[] {OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE};
    MatrixCursor c = new MatrixCursor(cols, 1);
    Object[] row = new Object[cols.length];
    for (int i = 0; i < cols.length; i++) {
      if (OpenableColumns.DISPLAY_NAME.equals(cols[i])) {
        row[i] = f.getName();
      } else if (OpenableColumns.SIZE.equals(cols[i])) {
        row[i] = f.length();
      }
    }
    c.addRow(row);
    return c;
  }

  @Override
  public Uri insert(Uri uri, ContentValues values) {
    throw new UnsupportedOperationException("Read-only");
  }

  @Override
  public int delete(Uri uri, String selection, String[] selectionArgs) {
    throw new UnsupportedOperationException("Read-only");
  }

  @Override
  public int update(Uri uri, ContentValues values, String selection, String[] selectionArgs) {
    throw new UnsupportedOperationException("Read-only");
  }
}
