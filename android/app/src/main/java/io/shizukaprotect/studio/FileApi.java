package io.shizukaprotect.studio;

import android.util.Base64;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.ByteBuffer;
import java.nio.charset.CharacterCodingException;
import java.nio.charset.Charset;
import java.nio.charset.CodingErrorAction;
import java.nio.charset.StandardCharsets;
import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.Locale;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

/** Filesystem operations for the UI file browser. All methods are called on a background thread. */
final class FileApi {
  /** fs.read upper bound: a single response is copied across the bridge to JS, several times over. */
  static final int MAX_READ = 32 << 20;
  /**
   * Max bytes returned for binary files (Base64). The UI only looks at headers for binary files, or
   * asks for the first 1 MB for a hex view; Base64-encoding a 16 MB bytecode would waste ~100 MB.
   */
  static final int MAX_BINARY = 2 << 20;

  private FileApi() {}

  /** Lists a directory's contents. */
  static JSONObject list(File dir, boolean hasBroadAccess) throws IOException, JSONException {
    File[] kids = dir.listFiles();
    if (kids == null) {
      if (!dir.exists()) {
        throw new IOException("Folder not found: " + dir);
      }
      throw new IOException(
          hasBroadAccess
              ? "This folder cannot be read (Android/data and Android/obb are off-limits to apps)."
              : "No access to this folder. Bring files in with \"Import from device\".");
    }
    JSONArray entries = new JSONArray();
    for (File k : kids) {
      entries.put(
          new JSONObject()
              .put("name", k.getName())
              .put("dir", k.isDirectory())
              .put("size", k.length())
              .put("mtime", k.lastModified()));
    }
    File parent = dir.getParentFile();
    return new JSONObject()
        .put("path", dir.getAbsolutePath())
        .put("parent", parent == null || !parent.canRead() ? JSONObject.NULL : parent.getPath())
        .put("entries", entries);
  }

  /**
   * Reads the first {@code max} bytes; returns Base64 for binary files, otherwise text. Text is
   * decoded as UTF-16 (BOM), UTF-8 (with or without BOM), or Windows-1254 when it is not valid UTF-8.
   */
  static JSONObject read(File f, int max) throws IOException, JSONException {
    if (f.isDirectory()) {
      throw new IOException("This is a folder, not a file: " + f);
    }
    if (!f.isFile()) {
      throw new IOException("File not found: " + f);
    }
    if (!f.canRead()) {
      throw new IOException("File cannot be read (no permission): " + f);
    }
    if (max <= 0) {
      max = 2 << 20;
    }
    max = Math.min(max, MAX_READ);
    long size = f.length();
    byte[] buf = readPrefix(f, (int) Math.min(size, max));
    boolean utf16 = isUtf16(buf);
    boolean binary = isLuaBytecode(buf);
    for (int i = 0; i < buf.length && !binary && !utf16; i++) {
      if (buf[i] == 0) {
        binary = true;
      }
    }
    if (binary && buf.length > MAX_BINARY) {
      buf = java.util.Arrays.copyOf(buf, MAX_BINARY);
    }
    boolean truncated = size > buf.length;
    JSONObject o =
        new JSONObject()
            .put("path", f.getAbsolutePath())
            .put("size", size)
            .put("truncated", truncated)
            .put("binary", binary);
    if (binary) {
      o.put("b64", Base64.encodeToString(buf, Base64.NO_WRAP))
          .put("text", JSONObject.NULL)
          .put("encoding", JSONObject.NULL);
    } else {
      String[] enc = new String[1];
      o.put("text", decodeText(buf, truncated, enc)).put("encoding", enc[0]).put("b64", JSONObject.NULL);
    }
    return o;
  }

  private static boolean isUtf16(byte[] b) {
    return b.length >= 2
        && ((b[0] == (byte) 0xFF && b[1] == (byte) 0xFE) || (b[0] == (byte) 0xFE && b[1] == (byte) 0xFF));
  }

  private static String decodeText(byte[] b, boolean truncated, String[] encOut) {
    if (isUtf16(b)) {
      boolean le = b[0] == (byte) 0xFF;
      int n = (b.length - 2) & ~1;
      encOut[0] = le ? "utf-16le" : "utf-16be";
      return new String(b, 2, n, le ? StandardCharsets.UTF_16LE : StandardCharsets.UTF_16BE);
    }
    int off = 0;
    int end = b.length;
    boolean bom = end >= 3 && b[0] == (byte) 0xEF && b[1] == (byte) 0xBB && b[2] == (byte) 0xBF;
    if (bom) {
      off = 3;
    }
    if (truncated) {
      int k = 0;
      while (k < 3 && end - k - 1 >= off && (b[end - k - 1] & 0xC0) == 0x80) {
        k++;
      }
      if (end - k - 1 >= off && (b[end - k - 1] & 0xFF) >= 0xC0) {
        end = end - k - 1;
      }
    }
    try {
      String s =
          StandardCharsets.UTF_8
              .newDecoder()
              .onMalformedInput(CodingErrorAction.REPORT)
              .onUnmappableCharacter(CodingErrorAction.REPORT)
              .decode(ByteBuffer.wrap(b, off, end - off))
              .toString();
      encOut[0] = bom ? "utf-8-bom" : "utf-8";
      return s;
    } catch (CharacterCodingException e) {
      Charset tr =
          Charset.isSupported("windows-1254") ? Charset.forName("windows-1254") : StandardCharsets.ISO_8859_1;
      encOut[0] = tr.name().toLowerCase(Locale.ROOT);
      return new String(b, off, end - off, tr);
    }
  }

  /** Writes a text file; optionally keeps a backup under {@code backupDir} first. */
  static JSONObject write(File f, String text, File backupDir) throws IOException, JSONException {
    if (backupDir != null && f.isFile()) {
      mkdirs(backupDir);
      String stamp = new SimpleDateFormat("yyyyMMdd_HHmmss", Locale.ROOT).format(new Date());
      copy(f, new File(backupDir, stamp + "_" + f.getName()));
    }
    File parent = f.getParentFile();
    if (parent != null) {
      mkdirs(parent);
    }
    byte[] data = text.getBytes(StandardCharsets.UTF_8);
    writeAtomic(f, data);
    return new JSONObject().put("path", f.getAbsolutePath()).put("size", data.length);
  }

  /**
   * Writes to a temp file in the same folder, flushes to disk, and renames into place: a write
   * interrupted halfway (app killed, disk full) never leaves the user's file empty or half-written.
   * Falls back to a direct write when rename is unsupported (some storage providers).
   */
  static void writeAtomic(File f, byte[] data) throws IOException {
    File dir = f.getAbsoluteFile().getParentFile();
    File tmp = dir == null ? null : new File(dir, "." + f.getName() + ".shizuka-tmp");
    if (tmp != null) {
      boolean ok = false;
      try (FileOutputStream out = new FileOutputStream(tmp)) {
        out.write(data);
        out.getFD().sync();
        ok = true;
      } catch (IOException e) {
        // Cannot write a new file in this folder (e.g. only this one file is permitted): write directly.
      }
      if (ok && tmp.renameTo(f)) {
        return;
      }
      if (tmp.exists() && !tmp.delete()) {
        tmp.deleteOnExit();
      }
    }
    try (FileOutputStream out = new FileOutputStream(f)) {
      out.write(data);
      out.getFD().sync();
    }
  }

  static byte[] readAll(File f, long limit) throws IOException {
    if (f.length() > limit) {
      throw new IOException("File too large (" + (limit >> 20) + " MB limit)");
    }
    return readPrefix(f, (int) f.length());
  }

  private static byte[] readPrefix(File f, int len) throws IOException {
    byte[] buf = new byte[len];
    try (InputStream in = new FileInputStream(f)) {
      int off = 0;
      int n;
      while (off < len && (n = in.read(buf, off, len - off)) > 0) {
        off += n;
      }
    }
    return buf;
  }

  private static boolean isLuaBytecode(byte[] b) {
    return b.length >= 4 && b[0] == 0x1b && b[1] == 'L' && b[2] == 'u' && b[3] == 'a';
  }

  static void copy(File from, File to) throws IOException {
    try (InputStream in = new FileInputStream(from);
        OutputStream out = new FileOutputStream(to)) {
      byte[] buf = new byte[1 << 16];
      int n;
      while ((n = in.read(buf)) > 0) {
        out.write(buf, 0, n);
      }
    }
  }

  static void mkdirs(File dir) throws IOException {
    if (!dir.isDirectory() && !dir.mkdirs()) {
      throw new IOException("Could not create folder: " + dir);
    }
  }

  /**
   * Cleans path components: {@code ..}, empty parts and drive letters are dropped; control
   * characters (e.g. a newline in a capsule-header name) become underscores.
   */
  static String cleanRelative(String name) {
    StringBuilder out = new StringBuilder();
    for (String part : name.replaceAll("[\\x00-\\x1f\\x7f]", "_").replace('\\', '/').split("/")) {
      if (part.isEmpty() || part.equals(".") || part.equals("..") || part.contains(":")) {
        continue;
      }
      if (out.length() > 0) {
        out.append('/');
      }
      out.append(part);
    }
    return out.length() == 0 ? "file" : out.toString();
  }

  /** If a file of the same name exists, finds a free name in the form {@code name (1).ext}. */
  static File unique(File f) {
    if (!f.exists()) {
      return f;
    }
    String n = f.getName();
    int dot = n.lastIndexOf('.');
    String stem = dot > 0 ? n.substring(0, dot) : n;
    String ext = dot > 0 ? n.substring(dot) : "";
    for (int i = 1; ; i++) {
      File c = new File(f.getParentFile(), stem + " (" + i + ")" + ext);
      if (!c.exists()) {
        return c;
      }
    }
  }
}
