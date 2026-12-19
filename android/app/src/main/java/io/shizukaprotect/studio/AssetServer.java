package io.shizukaprotect.studio;

import android.content.res.AssetFileDescriptor;
import android.content.res.AssetManager;
import android.net.Uri;
import android.util.Log;
import android.webkit.WebResourceRequest;
import android.webkit.WebResourceResponse;
import java.io.ByteArrayInputStream;
import java.io.FileNotFoundException;
import java.io.IOException;
import java.io.InputStream;
import java.util.HashMap;
import java.util.Locale;
import java.util.Map;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * Serves the UI from {@code https://appassets.androidplatform.net/}.
 *
 * <p>As Android's docs recommend (the same reserved domain as {@code WebViewAssetLoader}), a safe
 * https origin is used instead of {@code file://}, so file access in the WebView can be turned off
 * entirely and bridge calls can be verified by origin. HTTP Range is supported for media.
 */
final class AssetServer {
  static final String HOST = "appassets.androidplatform.net";
  static final String ORIGIN = "https://" + HOST;
  static final String START_URL = ORIGIN + "/ui/index.html";

  private static final String TAG = "AssetServer";
  private static final Pattern RANGE = Pattern.compile("bytes=(\\d*)-(\\d*)");
  private static final Map<String, String> MIME = new HashMap<>();

  static {
    MIME.put("html", "text/html");
    MIME.put("js", "text/javascript");
    MIME.put("css", "text/css");
    MIME.put("svg", "image/svg+xml");
    MIME.put("png", "image/png");
    MIME.put("jpg", "image/jpeg");
    MIME.put("woff", "font/woff");
    MIME.put("woff2", "font/woff2");
    MIME.put("json", "application/json");
    MIME.put("txt", "text/plain");
    MIME.put("mp4", "video/mp4");
  }

  private final AssetManager assets;

  AssetServer(AssetManager assets) {
    this.assets = assets;
  }

  /** Does this URL belong to the app's own UI origin? */
  static boolean isOwn(Uri uri) {
    return uri != null && "https".equals(uri.getScheme()) && HOST.equals(uri.getHost());
  }

  /** Answers a request. Every off-app address is blocked (the app has no internet permission). */
  WebResourceResponse handle(WebResourceRequest request) {
    Uri uri = request.getUrl();
    if (!isOwn(uri)) {
      return error(403, "Forbidden");
    }
    String path = uri.getPath();
    if (path == null || path.contains("..") || !path.startsWith("/ui/")) {
      return error(404, "Not Found");
    }
    String asset = path.substring(1);
    String mime = mimeOf(asset);
    Map<String, String> headers = new HashMap<>();
    headers.put("Cache-Control", "no-cache");
    headers.put("X-Content-Type-Options", "nosniff");
    try {
      String range = request.getRequestHeaders().get("Range");
      AssetFileDescriptor fd = openFd(asset);
      if (fd == null) {
        String encoding = mime.startsWith("text/") || mime.endsWith("json") ? "utf-8" : null;
        return new WebResourceResponse(mime, encoding, 200, "OK", headers, assets.open(asset));
      }
      long size = fd.getLength();
      headers.put("Accept-Ranges", "bytes");
      InputStream in = fd.createInputStream();
      Matcher m = range == null ? null : RANGE.matcher(range.trim());
      if (m != null && m.matches() && size > 0) {
        long start;
        long end;
        try {
          if (m.group(1).isEmpty()) {
            // "bytes=-N": the last N bytes.
            long n = m.group(2).isEmpty() ? 0 : Long.parseLong(m.group(2));
            start = Math.max(0, size - n);
            end = size - 1;
          } else {
            start = Long.parseLong(m.group(1));
            end = m.group(2).isEmpty() ? size - 1 : Math.min(Long.parseLong(m.group(2)), size - 1);
          }
        } catch (NumberFormatException e) {
          start = Long.MAX_VALUE;  // produces 416 below
          end = 0;
        }
        if (start > end || start >= size) {
          in.close();
          headers.put("Content-Range", "bytes */" + size);
          return new WebResourceResponse(
              mime, null, 416, "Range Not Satisfiable", headers, empty());
        }
        skipFully(in, start);
        headers.put("Content-Range", "bytes " + start + "-" + end + "/" + size);
        headers.put("Content-Length", String.valueOf(end - start + 1));
        InputStream body = new LimitedInputStream(in, end - start + 1);
        return new WebResourceResponse(mime, null, 206, "Partial Content", headers, body);
      }
      headers.put("Content-Length", String.valueOf(size));
      return new WebResourceResponse(mime, null, 200, "OK", headers, in);
    } catch (FileNotFoundException e) {
      return error(404, "Not Found");
    } catch (IOException e) {
      Log.w(TAG, "Could not read asset: " + asset, e);
      return error(500, "Internal Error");
    }
  }

  /** A descriptor with a known length for assets packaged uncompressed (e.g. mp4). */
  private AssetFileDescriptor openFd(String asset) throws IOException {
    try {
      return assets.openFd(asset);
    } catch (FileNotFoundException e) {
      // Compressed asset: openFd is unsupported, serve it as a plain stream. If it is truly
      // missing, assets.open() throws the same exception again.
      return null;
    }
  }

  private static void skipFully(InputStream in, long n) throws IOException {
    while (n > 0) {
      long s = in.skip(n);
      if (s <= 0) {
        if (in.read() < 0) {
          throw new IOException("Unexpected end of file");
        }
        s = 1;
      }
      n -= s;
    }
  }

  private static String mimeOf(String path) {
    int dot = path.lastIndexOf('.');
    String ext = dot < 0 ? "" : path.substring(dot + 1).toLowerCase(Locale.ROOT);
    String mime = MIME.get(ext);
    return mime != null ? mime : "application/octet-stream";
  }

  private static WebResourceResponse error(int code, String reason) {
    return new WebResourceResponse("text/plain", "utf-8", code, reason, new HashMap<>(), empty());
  }

  private static InputStream empty() {
    return new ByteArrayInputStream(new byte[0]);
  }

  /** A stream that yields at most {@code limit} bytes. */
  private static final class LimitedInputStream extends InputStream {
    private final InputStream in;
    private long left;

    LimitedInputStream(InputStream in, long limit) {
      this.in = in;
      this.left = limit;
    }

    @Override
    public int read() throws IOException {
      if (left <= 0) {
        return -1;
      }
      int b = in.read();
      if (b >= 0) {
        left--;
      }
      return b;
    }

    @Override
    public int read(byte[] buf, int off, int len) throws IOException {
      if (left <= 0) {
        return -1;
      }
      int n = in.read(buf, off, (int) Math.min(len, left));
      if (n > 0) {
        left -= n;
      }
      return n;
    }

    @Override
    public void close() throws IOException {
      in.close();
    }
  }
}
