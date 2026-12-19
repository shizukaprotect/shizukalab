package io.shizukaprotect.studio;

import android.util.Base64;
import io.shizukaprotect.engine.Engine;
import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

/** Lua Lab: calls the native Lua engine and writes any produced files into the project folder. */
final class LuaLab {
  /**
   * Input limit. The engine copies the input a few times (JNI, source normalization, the Lua
   * parser) and an inspect result returns source + listing together; 64 MB of input exhausted
   * memory on mid-range phones. The UI opens at most 16 MB of text anyway.
   */
  static final long MAX_INPUT = 32L << 20;

  private LuaLab() {}

  /** Engine status; {@code null} if the engine could not be loaded. */
  static JSONObject status() {
    try {
      return new JSONObject(Engine.run("status", "", null, "{}"));
    } catch (JSONException | LinkageError e) {
      return null;
    }
  }

  /**
   * Runs a Lua Lab operation.
   *
   * @param params {@code op}, {@code name}, the input ({@code path} | {@code text} | {@code b64})
   *     and {@code opts}
   * @param outDir the {@code lualab} folder where outputs are written
   * @return for ops that produce files (compile, restore, extract) a {@link JSONObject} with the
   *     saved files; for the others the engine's JSON verbatim ({@link Bridge.RawJson}) so a large
   *     inspect result is not parsed and re-serialized in Java
   */
  static Object run(JSONObject params, File outDir) throws IOException, JSONException {
    String op = params.getString("op");
    String name = params.optString("name", "");
    byte[] data;
    if (has(params, "path")) {
      File f = new File(params.getString("path"));
      data = FileApi.readAll(f, MAX_INPUT);
      if (name.isEmpty()) {
        name = f.getName();
      }
    } else if (has(params, "text")) {
      String text = params.getString("text");
      // Up to 3 bytes per char in UTF-8 (BMP); a cheap pre-check, then the exact limit.
      if (text.length() > MAX_INPUT) {
        throw tooBig();
      }
      data = text.getBytes(StandardCharsets.UTF_8);
    } else if (has(params, "b64")) {
      String b64 = params.getString("b64");
      if (b64.length() / 4 * 3 > MAX_INPUT) {
        throw tooBig();
      }
      try {
        data = Base64.decode(b64, Base64.DEFAULT);
      } catch (IllegalArgumentException e) {
        throw new IOException("Invalid Base64 data");
      }
    } else {
      data = new byte[0];
    }
    if (data.length > MAX_INPUT) {
      throw tooBig();
    }
    JSONObject opts = params.optJSONObject("opts");
    String json = Engine.run(op, name, data, opts == null ? "{}" : opts.toString());
    data = null;  // release the large input while the result is processed
    if (!producesOutputs(op)) {
      return new Bridge.RawJson(json);
    }
    JSONObject result = new JSONObject(json);
    JSONArray outputs = result.optJSONArray("outputs");
    if (outputs != null) {
      result.put("outputs", save(outputs, outDir));
    }
    return result;
  }

  private static boolean producesOutputs(String op) {
    return "compile".equals(op) || "restore".equals(op) || "extract".equals(op);
  }

  private static IOException tooBig() {
    return new IOException("File too large (" + (MAX_INPUT >> 20) + " MB limit)");
  }

  private static JSONArray save(JSONArray outputs, File outDir) throws IOException, JSONException {
    JSONArray saved = new JSONArray();
    for (int i = 0; i < outputs.length(); i++) {
      JSONObject o = outputs.getJSONObject(i);
      byte[] bytes = Base64.decode(o.getString("data"), Base64.DEFAULT);
      o.remove("data");
      String sub = o.optString("sub", "");
      File dir = sub.isEmpty() ? outDir : new File(outDir, FileApi.cleanRelative(sub));
      File dst = FileApi.unique(new File(dir, FileApi.cleanRelative(o.getString("name"))));
      File parent = dst.getParentFile();
      if (parent != null) {
        FileApi.mkdirs(parent);
      }
      FileApi.writeAtomic(dst, bytes);
      saved.put(
          new JSONObject()
              .put("name", dst.getName())
              .put("sub", sub)
              .put("path", dst.getAbsolutePath())
              .put("size", bytes.length));
    }
    return saved;
  }

  private static boolean has(JSONObject o, String key) {
    return o.has(key) && !o.isNull(key);
  }
}
