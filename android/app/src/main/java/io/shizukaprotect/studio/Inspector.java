package io.shizukaprotect.studio;

import io.shizukaprotect.engine.Engine;
import java.io.IOException;
import org.json.JSONException;
import org.json.JSONObject;

/**
 * IDA-style inspection session driven in-process through {@link Engine#serve}.
 *
 * <p>There is no separate executable: the engine's {@code serve} handler runs inside {@code
 * libshizuka.so}, holding one inspection {@code Session} (open file, workspace, staged edits). Each
 * request is one line of the serve protocol — {@code {"id":N,"cmd":"open","file":"…"}} and so on —
 * and the reply is {@code {"id":N,"ok":true,"result":{…}}} or {@code {"id":N,"ok":false,"error":…}}.
 *
 * <p>The session is stateful, so every request must be serialized: {@link Bridge} dispatches all
 * {@code ida} calls onto a single-threaded executor, and this class is additionally synchronized.
 * The project {@code home} (where rename/comment sidecars live) is passed on every call; the native
 * side resets the open session if it changes.
 */
final class Inspector {
  private final Object lock = new Object();
  private long nextId = 1;

  /**
   * Sends one serve request and returns its {@code result} object.
   *
   * @param request the request fields, e.g. {@code {"cmd":"open","file":"…"}}; an {@code id} is added
   * @param home the current project home directory
   * @return the serve {@code result} object (never {@code null})
   * @throws IOException if the engine reports an error for the request
   */
  JSONObject call(JSONObject request, String home) throws IOException, JSONException {
    synchronized (lock) {
      long id = nextId++;
      request.put("id", id);
      String replyText = Engine.serve(home == null ? "" : home, request.toString());
      JSONObject reply = new JSONObject(replyText);
      if (!reply.optBoolean("ok", false)) {
        throw new IOException(reply.optString("error", "inspection error"));
      }
      JSONObject result = reply.optJSONObject("result");
      return result == null ? new JSONObject() : result;
    }
  }

  /** Best-effort close of the open session (ignores errors; e.g. nothing was open). */
  void close(String home) {
    try {
      call(new JSONObject().put("cmd", "close"), home);
    } catch (IOException | JSONException ignored) {
      // Nothing open, or the engine is gone; nothing to do.
    }
  }
}
